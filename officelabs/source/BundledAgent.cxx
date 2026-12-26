/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

#include <officelabs/AgentIdentity.hxx>
#include <officelabs/BundledAgent.hxx>

#include <osl/process.h>
#include <rtl/ustring.hxx>
#include <sal/log.hxx>

#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>

#include <atomic>
#include <chrono>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <sstream>

#ifdef MACOSX
#include <mutex>

#include <rtl/bootstrap.hxx>
#include <rtl/string.hxx>
#include <rtl/ustring.hxx>

#include <arpa/inet.h>
#include <fcntl.h>
#include <libproc.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#elif defined _WIN32
#include <prewin.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <postwin.h>
#endif

namespace officelabs {

namespace {

std::string_view trim(std::string_view s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return s;
}

bool isValidKey(std::string_view k)
{
    if (k.empty() || !(std::isalpha(static_cast<unsigned char>(k[0])) || k[0] == '_'))
        return false;
    for (char c : k)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_'))
            return false;
    return true;
}

/// The string at pPath ("a.b") in a JSON text, empty when there is none.
std::string jsonString(std::string_view aJson, const char* pPath)
{
    boost::property_tree::ptree aTree;
    try
    {
        std::istringstream aStream{ std::string(aJson) };
        boost::property_tree::read_json(aStream, aTree);
    }
    catch (const boost::property_tree::ptree_error&)
    {
        return {};
    }
    // property_tree keeps no JSON types: null reads as "null", an object as "".
    const auto aChild = aTree.get_child_optional(pPath);
    return (aChild && aChild->empty()) ? aChild->data() : std::string();
}

} // namespace

void parseConfig(std::string_view text, std::map<std::string, std::string>& io)
{
    while (!text.empty())
    {
        const auto nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text = (nl == std::string_view::npos) ? std::string_view() : text.substr(nl + 1);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        line = trim(line);
        if (line.empty() || line.front() == '#')
            continue;
        const auto eq = line.find('=');
        if (eq == std::string_view::npos)
            continue;
        const std::string_view key = trim(line.substr(0, eq));
        if (!isValidKey(key))
            continue;
        const std::string_view value = line.substr(eq + 1);
        std::size_t start = 0;
        while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start])))
            ++start;
        io[std::string(key)] = std::string(value.substr(start));
    }
}

bool isReusableAgentHealth(std::string_view body, std::string_view ownIdentity)
{
    return !ownIdentity.empty() && jsonString(body, "status") == "healthy"
           && jsonString(body, "uno_transport") == "pipe" && jsonString(body, "uid") == ownIdentity;
}

#ifdef MACOSX
namespace {

/// The process of uid that listens on 127.0.0.1:nPort, 0 when there is none.
pid_t listenerPid(std::uint16_t nPort, uid_t uid)
{
    int nBytes = ::proc_listpids(PROC_UID_ONLY, uid, nullptr, 0);
    if (nBytes <= 0)
        return 0;
    // Room for processes started between the two calls.
    std::vector<pid_t> aPids(static_cast<std::size_t>(nBytes) / sizeof(pid_t) + 64);
    nBytes = ::proc_listpids(PROC_UID_ONLY, uid, aPids.data(),
                             static_cast<int>(aPids.size() * sizeof(pid_t)));
    if (nBytes <= 0)
        return 0;
    aPids.resize(static_cast<std::size_t>(nBytes) / sizeof(pid_t));

    for (const pid_t nPid : aPids)
    {
        if (nPid <= 0)
            continue;
        int nFdBytes = ::proc_pidinfo(nPid, PROC_PIDLISTFDS, 0, nullptr, 0);
        if (nFdBytes <= 0)
            continue;
        std::vector<proc_fdinfo> aFds(static_cast<std::size_t>(nFdBytes) / sizeof(proc_fdinfo)
                                      + 16);
        nFdBytes = ::proc_pidinfo(nPid, PROC_PIDLISTFDS, 0, aFds.data(),
                                  static_cast<int>(aFds.size() * sizeof(proc_fdinfo)));
        if (nFdBytes <= 0)
            continue;
        aFds.resize(static_cast<std::size_t>(nFdBytes) / sizeof(proc_fdinfo));

        for (const proc_fdinfo& rFd : aFds)
        {
            if (rFd.proc_fdtype != PROX_FDTYPE_SOCKET)
                continue;
            socket_fdinfo aInfo;
            if (::proc_pidfdinfo(nPid, rFd.proc_fd, PROC_PIDFDSOCKETINFO, &aInfo, sizeof aInfo)
                != static_cast<int>(sizeof aInfo))
                continue;
            if (aInfo.psi.soi_kind != SOCKINFO_TCP)
                continue;
            const tcp_sockinfo& rTcp = aInfo.psi.soi_proto.pri_tcp;
            const in_sockinfo& rIn = rTcp.tcpsi_ini;
            if (rTcp.tcpsi_state != TSI_S_LISTEN || !(rIn.insi_vflag & INI_IPV4)
                || ntohs(static_cast<std::uint16_t>(rIn.insi_lport)) != nPort)
                continue;
            if (ntohl(rIn.insi_laddr.ina_46.i46a_addr4.s_addr) == INADDR_LOOPBACK)
                return nPid;
        }
    }
    return 0;
}

} // namespace

bool isListenerOwnedBy(std::uint16_t nPort, uid_t uid) { return listenerPid(nPort, uid) != 0; }
#elif defined _WIN32
namespace {

/// A TCP listener table for nFamily, or an empty buffer when it cannot be read.
std::vector<unsigned char> listenerTable(ULONG nFamily)
{
    std::vector<unsigned char> aBuf;
    DWORD nSize = 0;
    // The table can grow between the size query and the read.
    for (int i = 0; i < 4; ++i)
    {
        const DWORD rc = ::GetExtendedTcpTable(aBuf.empty() ? nullptr : aBuf.data(), &nSize,
                                               FALSE, nFamily, TCP_TABLE_OWNER_PID_LISTENER, 0);
        if (rc == NO_ERROR)
            return aBuf;
        if (rc != ERROR_INSUFFICIENT_BUFFER)
            break;
        aBuf.resize(nSize);
    }
    return {};
}

/// The port of a table row: network byte order in the low 16 bits of dwLocalPort.
std::uint16_t rowPort(DWORD nLocalPort)
{
    const auto* p = reinterpret_cast<const unsigned char*>(&nLocalPort);
    return static_cast<std::uint16_t>(p[0] << 8 | p[1]);
}

bool isProcessOwnedBy(DWORD nPid, PSID pUserSid)
{
    HANDLE hProcess = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, nPid);
    if (!hProcess)
        return false;
    HANDLE hToken = nullptr;
    const BOOL bToken = ::OpenProcessToken(hProcess, TOKEN_QUERY, &hToken);
    ::CloseHandle(hProcess);
    if (!bToken)
        return false;
    DWORD nSize = 0;
    ::GetTokenInformation(hToken, TokenUser, nullptr, 0, &nSize);
    std::vector<unsigned char> aUser(nSize);
    const bool bOwned
        = nSize > 0 && ::GetTokenInformation(hToken, TokenUser, aUser.data(), nSize, &nSize)
          && ::EqualSid(reinterpret_cast<TOKEN_USER*>(aUser.data())->User.Sid, pUserSid);
    ::CloseHandle(hToken);
    return bOwned;
}

} // namespace

bool isListenerOwnedBy(std::uint16_t nPort, void* pUserSid)
{
    std::vector<DWORD> aPids;

    const std::vector<unsigned char> aTable4 = listenerTable(AF_INET);
    if (aTable4.empty())
        return false;
    const auto* pTable4 = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(aTable4.data());
    for (DWORD i = 0; i < pTable4->dwNumEntries; ++i)
    {
        const MIB_TCPROW_OWNER_PID& rRow = pTable4->table[i];
        if (rowPort(rRow.dwLocalPort) != nPort)
            continue;
        const auto* pAddr = reinterpret_cast<const unsigned char*>(&rRow.dwLocalAddr);
        if (!(pAddr[0] == 127 && pAddr[1] == 0 && pAddr[2] == 0 && pAddr[3] == 1))
            return false;
        aPids.push_back(rRow.dwOwningPid);
    }

    const std::vector<unsigned char> aTable6 = listenerTable(AF_INET6);
    if (aTable6.empty())
        return false;
    const auto* pTable6 = reinterpret_cast<const MIB_TCP6TABLE_OWNER_PID*>(aTable6.data());
    for (DWORD i = 0; i < pTable6->dwNumEntries; ++i)
    {
        const MIB_TCP6ROW_OWNER_PID& rRow = pTable6->table[i];
        if (rowPort(rRow.dwLocalPort) != nPort)
            continue;
        static const unsigned char aLoopback6[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
        if (std::memcmp(rRow.ucLocalAddr, aLoopback6, sizeof aLoopback6) != 0)
            return false;
        aPids.push_back(rRow.dwOwningPid);
    }

    if (aPids.empty())
        return false;
    for (const DWORD nPid : aPids)
        if (!isProcessOwnedBy(nPid, static_cast<PSID>(pUserSid)))
            return false;
    return true;
}
#endif

sal_uInt16 agentPort()
{
    OUString sEnv;
    if (osl_getEnvironment(u"OFFICELABS_AGENT_PORT"_ustr.pData, &sEnv.pData) == osl_Process_E_None
        && !sEnv.isEmpty())
    {
        bool bDigits = sEnv.getLength() <= 5;
        for (sal_Int32 i = 0; bDigits && i < sEnv.getLength(); ++i)
            bDigits = sEnv[i] >= '0' && sEnv[i] <= '9';

        const sal_Int32 nPort = bDigits ? sEnv.toInt32() : 0;
        if (nPort > 0 && nPort <= 65535)
            return static_cast<sal_uInt16>(nPort);

        SAL_WARN("officelabs.cef", "ignoring an invalid OFFICELABS_AGENT_PORT");
    }
    return 8766;
}

std::vector<std::string> buildEnv(const std::map<std::string, std::string>& cfg)
{
    std::map<std::string, std::string> env{
        { "LLM_COMPLETION_MODEL", "officelabs-inline" },
        { "OFFICELABS_CHANNEL", "production" },
        { "SKIP_UNO", "1" },
    };
    for (const auto& [k, v] : cfg)
        env[k] = v;
    if (const char* home = std::getenv("HOME"))
        env["HOME"] = home;
    env["PATH"] = "/usr/bin:/bin";
#ifdef MACOSX
    // The agent shuts down when this process is gone (officelabs-project#486).
    env["OFFICELABS_APP_PID"] = std::to_string(::getpid());
#endif

    std::vector<std::string> out;
    for (const auto& [k, v] : env)
        out.push_back(k + "=" + v);
    return out;
}

namespace BundledAgent {

namespace {
const std::uint16_t AGENT_PORT = 8766;
std::atomic<State> g_eState{ State::Unknown };
}

#ifdef MACOSX

namespace {

pid_t g_nSpawnedPid = 0;
std::mutex g_aMutex;
std::once_flag g_aOnce;

bool fileExists(const std::string& path)
{
    struct stat st;
    return ::stat(path.c_str(), &st) == 0;
}

std::string readFile(const std::string& path)
{
    std::string out;
    int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0)
        return out;
    char buf[4096];
    ssize_t n;
    while ((n = ::read(fd, buf, sizeof buf)) > 0)
        out.append(buf, static_cast<std::size_t>(n));
    ::close(fd);
    return out;
}

void mkdirp(const std::string& path)
{
    std::size_t pos = 0;
    while ((pos = path.find('/', pos + 1)) != std::string::npos)
        ::mkdir(path.substr(0, pos).c_str(), 0700);
    ::mkdir(path.c_str(), 0700);
}

/// Connects to 127.0.0.1:nPort with a short timeout; returns the fd or -1.
int connectLocal(std::uint16_t nPort, int nTimeoutMs)
{
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(nPort);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int rc = ::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr);
    if (rc != 0 && errno == EINPROGRESS)
    {
        pollfd p{ fd, POLLOUT, 0 };
        int err = 0;
        socklen_t len = sizeof err;
        if (::poll(&p, 1, nTimeoutMs) == 1 && ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0
            && err == 0)
            rc = 0;
    }
    if (rc != 0)
    {
        ::close(fd);
        return -1;
    }
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) & ~O_NONBLOCK);
    timeval tv{ 1, 0 };
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    return fd;
}

struct HttpAnswer
{
    std::string aStatus; ///< three digits, empty without an HTTP answer
    std::string aBody;
};

/// GET rPath from the agent on 127.0.0.1:nPort, with rToken as session token if set.
HttpAnswer httpGet(std::uint16_t nPort, const std::string& rPath, const std::string& rToken = {})
{
    const int fd = connectLocal(nPort, 300);
    if (fd < 0)
        return {};
    // The agent answers 421 unless Host carries its port (LoopbackHostMiddleware).
    std::string req
        = "GET " + rPath + " HTTP/1.0\r\nHost: 127.0.0.1:" + std::to_string(nPort) + "\r\n";
    if (!rToken.empty())
        req += "X-OfficeLabs-Session: " + rToken + "\r\n";
    req += "\r\n";
    std::string resp;
    if (::send(fd, req.data(), req.size(), 0) > 0)
    {
        char buf[1024];
        ssize_t n;
        while ((n = ::recv(fd, buf, sizeof buf, 0)) > 0 && resp.size() < 8192)
            resp.append(buf, static_cast<std::size_t>(n));
    }
    ::close(fd);
    const std::size_t nBody = resp.find("\r\n\r\n");
    if (resp.compare(0, 5, "HTTP/") != 0 || resp.size() <= 12 || nBody == std::string::npos)
        return {};
    return { resp.substr(9, 3), resp.substr(nBody + 4) };
}

bool isPortInUse(std::uint16_t nPort)
{
    int fd = connectLocal(nPort, 300);
    if (fd < 0)
        return false;
    ::close(fd);
    return true;
}

struct ProcessInfo
{
    pid_t nParent = 0;
    std::uint64_t nStartedAt = 0; ///< in microseconds, 0 when the process is gone
};

ProcessInfo processInfo(pid_t nPid)
{
    proc_bsdinfo aInfo;
    if (::proc_pidinfo(nPid, PROC_PIDTBSDINFO, 0, &aInfo, sizeof aInfo)
        != static_cast<int>(sizeof aInfo))
        return {};
    return { static_cast<pid_t>(aInfo.pbi_ppid),
             aInfo.pbi_start_tvsec * 1000000 + aInfo.pbi_start_tvusec };
}

/// The officelabs-services folder of the app that started nPid as its agent, empty for
/// any other program. This is the path the kernel recorded when the process was
/// started, so it can still be read after the app was moved, replaced or deleted.
std::string servicesOfAgent(pid_t nPid)
{
    int aMib[] = { CTL_KERN, KERN_PROCARGS2, nPid };
    std::size_t nSize = 0;
    if (::sysctl(aMib, 3, nullptr, &nSize, nullptr, 0) != 0)
        return {};
    std::vector<char> aArgs(nSize);
    if (::sysctl(aMib, 3, aArgs.data(), &nSize, nullptr, 0) != 0 || nSize <= sizeof(int))
        return {};
    // The argument count comes first, then the path.
    const char* pProgram = aArgs.data() + sizeof(int);
    const std::string aProgram(pProgram, ::strnlen(pProgram, nSize - sizeof(int)));
    constexpr std::string_view PYTHON = "/python/bin/python3";
    if (!aProgram.ends_with("/officelabs-services" + std::string(PYTHON)))
        return {};
    return aProgram.substr(0, aProgram.size() - PYTHON.size());
}

bool isSameFolder(const std::string& rA, const std::string& rB)
{
    struct stat aA;
    struct stat aB;
    return ::stat(rA.c_str(), &aA) == 0 && ::stat(rB.c_str(), &aB) == 0 && aA.st_dev == aB.st_dev
           && aA.st_ino == aB.st_ino;
}

/// Whether the agent on nPort is the one that wrote this user's session.token.
bool knowsSessionToken(std::uint16_t nPort)
{
    const std::string aToken(readSessionToken());
    return !aToken.empty() && httpGet(nPort, "/theme").aStatus == "401"
           && httpGet(nPort, "/theme", aToken).aStatus == "200";
}

/// Ends the process that was started at nStartedAt: SIGTERM, and after 3 s SIGKILL
/// for it and everything it started.
void endProcess(pid_t nPid, std::uint64_t nStartedAt)
{
    const auto waitForEnd = [&] {
        for (int i = 0; i < 30; ++i)
        {
            ::waitpid(nPid, nullptr, WNOHANG); // when it is our child
            if (processInfo(nPid).nStartedAt != nStartedAt)
                return true;
            ::usleep(100 * 1000);
        }
        return false;
    };
    if (nStartedAt == 0 || processInfo(nPid).nStartedAt != nStartedAt)
    {
        ::waitpid(nPid, nullptr, WNOHANG);
        return;
    }
    ::kill(nPid, SIGTERM);
    if (waitForEnd())
        return;
    SAL_WARN("officelabs.agent", "agent ignored SIGTERM, sending SIGKILL");
    std::vector<pid_t> aTree{ nPid };
    for (std::size_t i = 0; i < aTree.size(); ++i)
    {
        pid_t aChildren[256];
        const int nBytes
            = ::proc_listpids(PROC_PPID_ONLY, aTree[i], aChildren, static_cast<int>(sizeof aChildren));
        for (int n = 0; n < nBytes / static_cast<int>(sizeof(pid_t)); ++n)
            if (aChildren[n] > 0)
                aTree.push_back(aChildren[n]);
    }
    for (const pid_t n : aTree)
        ::kill(n, SIGKILL);
    waitForEnd();
}

} // namespace

PortDecision claimPort(std::uint16_t nPort, const std::string& rServices)
{
    if (!isPortInUse(nPort))
        return PortDecision::Spawn;

    // The kernel must agree that this uid owns the 127.0.0.1 listener, and only then is
    // /health read and parsed: the uid in /health is self-asserted, the listener owner is
    // not, and the JSON parser is not fed a listener of another uid. XNU's in_pcbbind
    // refuses an unprivileged bind to 127.0.0.1 or the wildcard on a port another uid
    // holds at 127.0.0.1 (read in source, not measured with two users), so our 127.0.0.1
    // listener is the one serving the connection. A wildcard listener is refused: with
    // SO_REUSEPORT on it, another uid may bind the wildcard too. Still a check-then-use:
    // the agent can exit and be replaced after this returns.
    const std::string aOwn = std::to_string(::getuid());
    const pid_t nPid = listenerPid(nPort, ::getuid());
    if (nPid == 0)
    {
        SAL_WARN("officelabs.agent",
                 "the 127.0.0.1:" << nPort << " listener is not owned by uid " << aOwn);
        return PortDecision::Blocked;
    }
    const ProcessInfo aProcess = processInfo(nPid);
    const HttpAnswer aHealth = httpGet(nPort, "/health");
    const bool bHealthy = aHealth.aStatus == "200" && isReusableAgentHealth(aHealth.aBody, aOwn);
    const std::string aServices = servicesOfAgent(nPid);
    if (aServices.empty())
    {
        SAL_INFO("officelabs.agent", "the listener on :" << nPort << " was started by hand, "
                                                         << (bHealthy ? "reusing" : "not usable"));
        return bHealthy ? PortDecision::Reuse : PortDecision::Blocked;
    }

    // An agent whose app is gone (its parent is then launchd) is about to end itself.
    if (aProcess.nParent > 1 && isSameFolder(aServices, rServices))
    {
        if (!bHealthy)
            return PortDecision::Blocked;
        const std::string aShipped
            = jsonString(readFile(rServices + "/officelabs-source.json"), "agent.sha");
        if (!aShipped.empty() && jsonString(aHealth.aBody, "revision") == aShipped)
            return PortDecision::Reuse;
    }
    if (!knowsSessionToken(nPort))
    {
        SAL_WARN("officelabs.agent", "the agent on :" << nPort << " does not know our token");
        return PortDecision::Blocked;
    }
    SAL_INFO("officelabs.agent", "ending the agent of another app run, pid " << nPid);
    endProcess(nPid, aProcess.nStartedAt);
    return isPortInUse(nPort) ? PortDecision::Blocked : PortDecision::Spawn;
}

namespace {

void doStart()
{
    OUString aBase(u"$BRAND_BASE_DIR"_ustr);
    rtl::Bootstrap::expandMacros(aBase);
    OString aBaseUtf8 = OUStringToOString(aBase, RTL_TEXTENCODING_UTF8);
    std::string base(aBaseUtf8.getStr());
    if (base.compare(0, 7, "file://") == 0)
        base.erase(0, 7);
    SAL_INFO("officelabs.agent", "BRAND_BASE_DIR=" << base);

    const std::string services = base + "/Resources/officelabs-services";
    const std::string python = services + "/python/bin/python3";
    const std::string agentDir = services + "/agent";
    if (!fileExists(python))
    {
        // A dev instdir ships no agent; the launcher script starts one. Trust still
        // needs the live owner check in isAgentTrustedOn(), so a packaged app with a
        // broken bundle trusts only this uid's 127.0.0.1 listener (project#449).
        SAL_INFO("officelabs.agent", "no bundled agent: trusting only this uid's 127.0.0.1:"
                                         << AGENT_PORT << " listener");
        g_eState.store(State::Reuse);
        return;
    }

    const char* pHome = std::getenv("HOME");
    const std::string home = pHome ? pHome : "";

    std::map<std::string, std::string> cfg;
    parseConfig(readFile(services + "/officelabs.config"), cfg);
    if (!home.empty())
        parseConfig(readFile(home + "/Library/Application Support/OfficeLabs/officelabs.config"),
                    cfg);
    // F1 (sfx2 impl_showOfficeLabsDocs) reads the channel and both docs hosts from this
    // process's environment (officelabs-project#419).
    for (const char* key : { "OFFICELABS_CHANNEL", "OFFICELABS_DOCS_URL_PRODUCTION",
                             "OFFICELABS_DOCS_URL_DEVELOPMENT" })
    {
        if (const auto it = cfg.find(key); it != cfg.end())
            ::setenv(key, it->second.c_str(), 0);
    }

    const PortDecision eDecision = claimPort(AGENT_PORT, services);
    if (eDecision == PortDecision::Reuse)
    {
        SAL_INFO("officelabs.agent", "agent already healthy on :" << AGENT_PORT << ", reusing");
        g_eState.store(State::Reuse);
        return;
    }
    if (eDecision == PortDecision::Blocked)
    {
        SAL_WARN("officelabs.agent",
                 "port " << AGENT_PORT << " is held by a process that is not the OfficeLabs agent");
        g_eState.store(State::Blocked);
        return;
    }

    const std::string logDir = home + "/Library/Logs/OfficeLabs";
    mkdirp(logDir);
    const std::string logFile = logDir + "/agent.log";

    std::vector<std::string> envStrs = buildEnv(cfg);
    std::vector<char*> envp;
    for (auto& s : envStrs)
        envp.push_back(s.data());
    envp.push_back(nullptr);

    std::vector<std::string> argStrs{ python,    "-m",     "uvicorn", "src.main:app",
                                      "--app-dir", agentDir, "--host",  "127.0.0.1",
                                      "--port",  std::to_string(AGENT_PORT),
                                      "--log-level", "info",
                                      // stop() waits 3 s; a running request must not use them up
                                      "--timeout-graceful-shutdown", "1" };
    std::vector<char*> argv;
    for (auto& s : argStrs)
        argv.push_back(s.data());
    argv.push_back(nullptr);

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addchdir_np(&fa, agentDir.c_str());
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, logFile.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0600);
    posix_spawn_file_actions_adddup2(&fa, 1, 2);

    pid_t pid = 0;
    int rc = ::posix_spawn(&pid, python.c_str(), &fa, nullptr, argv.data(), envp.data());
    posix_spawn_file_actions_destroy(&fa);
    if (rc != 0)
    {
        SAL_WARN("officelabs.agent", "posix_spawn failed: " << rc);
        g_eState.store(State::Blocked);
        return;
    }
    std::lock_guard<std::mutex> lock(g_aMutex);
    g_nSpawnedPid = pid;
    g_eState.store(State::Spawn);
    SAL_INFO("officelabs.agent", "spawned bundled agent pid " << pid);
}

} // namespace

void ensureStarted()
{
    std::call_once(g_aOnce, doStart);
}

void stop()
{
    pid_t pid;
    {
        std::lock_guard<std::mutex> lock(g_aMutex);
        pid = g_nSpawnedPid;
        g_nSpawnedPid = 0;
    }
    if (pid > 0)
        endProcess(pid, processInfo(pid).nStartedAt);
}

#else

void ensureStarted() {}
void stop() {}

#endif

#if defined MACOSX || defined _WIN32
namespace {

// The last positive owner check: port << 48 | milliseconds of steady_clock, in one
// atomic so a reader never pairs one port with another check's time (fork#121, LOW 1).
std::atomic<std::uint64_t> g_nTrustedAt{ 0 };
constexpr std::uint64_t TRUST_TIME_MASK = (std::uint64_t(1) << 48) - 1;
constexpr std::uint64_t TRUST_TTL_MS = 1000;

bool isListenerOurs(std::uint16_t nPort)
{
#ifdef MACOSX
    return isListenerOwnedBy(nPort, ::getuid());
#else
    HANDLE hToken = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &hToken))
        return false;
    DWORD nSize = 0;
    ::GetTokenInformation(hToken, TokenUser, nullptr, 0, &nSize);
    std::vector<unsigned char> aUser(nSize);
    const bool bRead
        = nSize > 0 && ::GetTokenInformation(hToken, TokenUser, aUser.data(), nSize, &nSize);
    ::CloseHandle(hToken);
    return bRead
           && isListenerOwnedBy(nPort, reinterpret_cast<TOKEN_USER*>(aUser.data())->User.Sid);
#endif
}

} // namespace
#endif

bool isAgentTrustedOn(std::uint16_t nPort)
{
#if defined MACOSX || defined _WIN32
    const State eState = g_eState.load();
#ifdef MACOSX
    if (eState != State::Spawn && eState != State::Reuse)
        return false;
#else
    if (eState == State::Blocked)
        return false;
#endif
    // The decision alone is a check-then-use: a squatter can bind before our agent
    // does, or replace an agent that exited. The owner scan takes milliseconds and the
    // sidebar sends dozens of requests, so a positive result is kept for 1 s.
    const std::uint64_t nNow
        = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                         std::chrono::steady_clock::now().time_since_epoch())
                                         .count())
          & TRUST_TIME_MASK;
    const std::uint64_t nCached = g_nTrustedAt.load();
    if ((nCached >> 48) == nPort && ((nNow - nCached) & TRUST_TIME_MASK) < TRUST_TTL_MS)
        return true;
    if (!isListenerOurs(nPort))
        return false;
    g_nTrustedAt.store(std::uint64_t(nPort) << 48 | nNow);
    return true;
#else
    (void)nPort;
    return true;
#endif
}

bool isAgentTrusted() { return isAgentTrustedOn(agentPort()); }

bool isAgentPortUrl(std::string_view rUrl)
{
    const auto nScheme = rUrl.find("://");
    if (nScheme == std::string_view::npos)
        return false;
    std::string_view aAuthority = rUrl.substr(nScheme + 3);
    aAuthority = aAuthority.substr(0, aAuthority.find_first_of("/?#"));
    if (const auto nAt = aAuthority.rfind('@'); nAt != std::string_view::npos)
        aAuthority.remove_prefix(nAt + 1);
    // An IPv6 literal carries colons of its own; the port follows the ']'.
    const auto nBracket = aAuthority.rfind(']');
    const auto nColon = aAuthority.rfind(':');
    if (nColon == std::string_view::npos
        || (nBracket != std::string_view::npos && nColon < nBracket))
        return false;
    const std::string_view aPort = aAuthority.substr(nColon + 1);
    if (aPort.empty() || aPort.size() > 5)
        return false;
    unsigned nPort = 0;
    for (const char c : aPort)
    {
        if (c < '0' || c > '9')
            return false;
        nPort = nPort * 10 + static_cast<unsigned>(c - '0');
    }
    return nPort == agentPort();
}

bool refusesRequestTo(std::string_view rUrl) { return isAgentPortUrl(rUrl) && !isAgentTrusted(); }

void setStateForTesting(State eState)
{
    g_eState.store(eState);
#if defined MACOSX || defined _WIN32
    g_nTrustedAt.store(0);
#endif
}

} // namespace BundledAgent

} // namespace officelabs

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
