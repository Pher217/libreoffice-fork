/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <cppunit/TestAssert.h>
#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <officelabs/BundledAgent.hxx>

#include <osl/process.h>
#include <rtl/ustring.hxx>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#ifdef MACOSX
#include <arpa/inet.h>
#include <libproc.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#elif defined _WIN32
#include <prewin.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <postwin.h>
#endif

using namespace officelabs;

namespace
{
bool has(const std::vector<std::string>& v, const std::string& s)
{
    return std::find(v.begin(), v.end(), s) != v.end();
}

#ifdef _WIN32
using TestSocket = SOCKET;
void closeSocket(SOCKET s) { ::closesocket(s); }

/// A TCP socket bound to 127.0.0.1 (::1 when bV6; the wildcard when bWildcard) on
/// port rPort, or an ephemeral one when rPort is 0; listening when bListen. Returns
/// the socket and stores the port in rPort.
SOCKET openSocket(bool bListen, std::uint16_t& rPort, bool bWildcard = false, bool bV6 = false)
{
    static const bool bWsa = [] {
        WSADATA aData;
        return ::WSAStartup(MAKEWORD(2, 2), &aData) == 0;
    }();
    CPPUNIT_ASSERT(bWsa);
    const SOCKET s = ::socket(bV6 ? AF_INET6 : AF_INET, SOCK_STREAM, IPPROTO_TCP);
    CPPUNIT_ASSERT(s != INVALID_SOCKET);
    sockaddr_in aAddr4{};
    sockaddr_in6 aAddr6{};
    sockaddr* pAddr;
    int nLen;
    if (bV6)
    {
        aAddr6.sin6_family = AF_INET6;
        aAddr6.sin6_addr = bWildcard ? in6addr_any : in6addr_loopback;
        aAddr6.sin6_port = htons(rPort);
        pAddr = reinterpret_cast<sockaddr*>(&aAddr6);
        nLen = sizeof aAddr6;
    }
    else
    {
        aAddr4.sin_family = AF_INET;
        aAddr4.sin_addr.s_addr = htonl(bWildcard ? INADDR_ANY : INADDR_LOOPBACK);
        aAddr4.sin_port = htons(rPort);
        pAddr = reinterpret_cast<sockaddr*>(&aAddr4);
        nLen = sizeof aAddr4;
    }
    CPPUNIT_ASSERT_EQUAL(0, ::bind(s, pAddr, nLen));
    if (bListen)
        CPPUNIT_ASSERT_EQUAL(0, ::listen(s, 1));
    CPPUNIT_ASSERT_EQUAL(0, ::getsockname(s, pAddr, &nLen));
    rPort = ntohs(bV6 ? aAddr6.sin6_port : aAddr4.sin_port);
    return s;
}

SOCKET openWildcardListener(std::uint16_t& rPort) { return openSocket(true, rPort, true); }

/// This process's token user SID, kept in rBuf.
void* currentUserSid(std::vector<unsigned char>& rBuf)
{
    HANDLE hToken = nullptr;
    CPPUNIT_ASSERT(::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &hToken));
    DWORD nSize = 0;
    ::GetTokenInformation(hToken, TokenUser, nullptr, 0, &nSize);
    rBuf.resize(nSize);
    const BOOL bOk = ::GetTokenInformation(hToken, TokenUser, rBuf.data(), nSize, &nSize);
    ::CloseHandle(hToken);
    CPPUNIT_ASSERT(bOk);
    return reinterpret_cast<TOKEN_USER*>(rBuf.data())->User.Sid;
}
#endif

#ifdef MACOSX
/// A TCP socket bound to nAddr on an ephemeral port; listening when bListen.
/// Returns the fd and stores the port in rPort.
int openSocket(bool bListen, std::uint16_t& rPort, in_addr_t nAddr = INADDR_LOOPBACK)
{
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    CPPUNIT_ASSERT(fd >= 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(nAddr);
    CPPUNIT_ASSERT_EQUAL(0, ::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr));
    if (bListen)
        CPPUNIT_ASSERT_EQUAL(0, ::listen(fd, 1));
    socklen_t len = sizeof addr;
    CPPUNIT_ASSERT_EQUAL(0, ::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len));
    rPort = ntohs(addr.sin_port);
    return fd;
}

/// Answers one HTTP request on the listening fd with 200 and body, then closes the
/// connection. A connection without a request, the port check, is skipped. Like the agent's LoopbackHostMiddleware, it answers 421 unless the
/// Host names 127.0.0.1 with this port. Gives up after 5 s without a client, so a
/// check that never connects cannot hang the test.
void serveOneHealth(int nListenFd, std::uint16_t nPort, std::string aBody)
{
    int fd = -1;
    std::string aRequest;
    while (aRequest.empty())
    {
        if (fd >= 0)
            ::close(fd);
        pollfd aPoll{ nListenFd, POLLIN, 0 };
        if (::poll(&aPoll, 1, 5000) != 1)
            return;
        fd = ::accept(nListenFd, nullptr, nullptr);
        if (fd < 0)
            return;
        char buf[512];
        ssize_t n;
        while (aRequest.find("\r\n\r\n") == std::string::npos
               && (n = ::recv(fd, buf, sizeof buf, 0)) > 0)
            aRequest.append(buf, static_cast<std::size_t>(n));
    }
    const bool bHostOk
        = aRequest.find("\r\nHost: 127.0.0.1:" + std::to_string(nPort) + "\r\n")
          != std::string::npos;
    const std::string aResponse
        = bHostOk ? "HTTP/1.0 200 OK\r\nContent-Type: application/json\r\n\r\n" + aBody
                  : std::string("HTTP/1.0 421 Misdirected Request\r\n\r\n");
    ::send(fd, aResponse.data(), aResponse.size(), 0);
    ::close(fd);
}

/// claimPort against a listener of this process on 127.0.0.1 that serves aBody as
/// /health once.
PortDecision claimWithHealth(const std::string& aBody)
{
    std::uint16_t nPort = 0;
    const int fd = openSocket(true, nPort);
    std::thread aServer(serveOneHealth, fd, nPort, aBody);
    const PortDecision eDecision = BundledAgent::claimPort(nPort, "/nowhere");
    aServer.join();
    ::close(fd);
    return eDecision;
}

/// Stands in for the agent: /health, and /theme behind the session token. Arguments:
/// port, revision, the token it accepts ("any" for all, also none), "stubborn" to ignore
/// SIGTERM and start a child, and the file for its process ids.
constexpr std::string_view FAKE_AGENT = R"PERL(
use strict; use warnings; use IO::Socket::INET;
my ($port, $revision, $token, $mode, $pids) = @ARGV;
my $child = '';
if ($mode eq 'stubborn') {
    $SIG{TERM} = 'IGNORE';
    $child = fork();
    if (!$child) { sleep 60; exit 0; }
}
my $server = IO::Socket::INET->new(LocalAddr => '127.0.0.1', LocalPort => $port,
    Listen => 5, ReuseAddr => 1) or die;
open(my $out, '>', "$pids.tmp") or die; print $out "$$ $child"; close $out;
rename("$pids.tmp", $pids);
while (1) {
    my $client = $server->accept() or next;
    my $request = '';
    while (my $line = <$client>) { $request .= $line; last if $line eq "\r\n"; }
    my ($status, $body) = ('404 Not Found', '');
    if ($request =~ m{^GET /health }) {
        ($status, $body) = ('200 OK', qq({"status":"healthy","uid":"$<","uno_transport":"pipe","revision":"$revision"}));
    } elsif ($request =~ m{^GET /theme }) {
        my ($given) = $request =~ m{X-OfficeLabs-Session: (\S+)};
        $status = $token eq 'any' || ($given // '') eq $token ? '200 OK' : '401 Unauthorized';
    }
    print $client "HTTP/1.0 $status\r\n\r\n$body";
    close $client;
}
)PERL";

const std::string TOKEN(43, 'a');

/// A FAKE_AGENT process. HOME is a temporary folder with TOKEN as session token.
class FakeAgent
{
public:
    explicit FakeAgent(const char* pToken = nullptr, const char* pMode = "plain")
        : m_aToken(pToken ? pToken : TOKEN)
        , m_aMode(pMode)
    {
        char aDir[] = "/tmp/officelabs-agent-XXXXXX";
        CPPUNIT_ASSERT(::mkdtemp(aDir));
        m_aDir = aDir;
        if (const char* pHome = std::getenv("HOME"))
            m_aHome = pHome;
        ::setenv("HOME", aDir, 1);
        std::filesystem::create_directories(m_aDir / ".officelabs");
        std::ofstream(m_aDir / ".officelabs/session.token") << TOKEN;
        std::ofstream(m_aDir / "agent.pl") << FAKE_AGENT;
    }

    ~FakeAgent()
    {
        for (const pid_t n : { m_nPid, m_nChild })
            if (n > 0 && isRunning(n))
                ::kill(n, SIGKILL);
        ::waitpid(m_nPid, nullptr, 0);
        ::setenv("HOME", m_aHome.c_str(), 1);
        std::filesystem::remove_all(m_aDir);
    }

    /// The services folder of the app rApp, with a stamp for rRevision unless empty.
    std::string services(const std::string& rApp, const std::string& rRevision)
    {
        const auto aServices = m_aDir / (rApp + ".app/Contents/Resources/officelabs-services");
        std::filesystem::create_directories(aServices / "python/bin");
        std::error_code ec;
        std::filesystem::create_symlink(perl(), aServices / "python/bin/python3", ec);
        if (!rRevision.empty())
            std::ofstream(aServices / "officelabs-source.json")
                << R"({"agent":{"repo":"officelabs-agent","sha":")" << rRevision << R"("}})";
        return aServices.string();
    }

    /// Starts it with rProgram, as a child of this process or, when bOrphan, of launchd.
    void start(const std::string& rProgram, const std::string& rRevision, bool bOrphan = false)
    {
        const int fd = openSocket(false, m_nPort);
        ::close(fd);
        const std::string aPids = (m_aDir / "pids").string();
        std::vector<std::string> aArgs{ rProgram,  (m_aDir / "agent.pl").string(),
                                        std::to_string(m_nPort), rRevision, m_aToken, m_aMode, aPids };
        if (bOrphan)
            aArgs.insert(aArgs.begin(), { "/bin/sh", "-c", "\"$0\" \"$@\" &" });
        std::vector<char*> aArgv;
        for (auto& r : aArgs)
            aArgv.push_back(r.data());
        aArgv.push_back(nullptr);
        pid_t nStarted = 0;
        CPPUNIT_ASSERT_EQUAL(0, ::posix_spawn(&nStarted, aArgv[0], nullptr, nullptr, aArgv.data(),
                                              environ));
        if (bOrphan)
            ::waitpid(nStarted, nullptr, 0);
        for (int i = 0; i < 100 && !std::filesystem::exists(aPids); ++i)
            ::usleep(100 * 1000);
        std::ifstream(aPids) >> m_nPid >> m_nChild;
        CPPUNIT_ASSERT(m_nPid > 0);
    }

    /// The interpreter itself: /usr/bin/perl only starts it, and that would replace the
    /// path the program was started with.
    static std::string perl()
    {
        for (const auto& rEntry : std::filesystem::directory_iterator("/usr/bin"))
            if (rEntry.path().filename().string().rfind("perl5.", 0) == 0)
                return rEntry.path().string();
        CPPUNIT_FAIL("no perl in /usr/bin");
    }
    std::uint16_t port() const { return m_nPort; }
    bool runs() const { return isRunning(m_nPid); }
    bool childRuns() const { return isRunning(m_nChild); }

private:
    static bool isRunning(pid_t n)
    {
        proc_bsdinfo aInfo;
        return ::proc_pidinfo(n, PROC_PIDTBSDINFO, 0, &aInfo, sizeof aInfo) > 0;
    }

    std::filesystem::path m_aDir;
    std::string m_aHome;
    std::string m_aToken;
    std::string m_aMode;
    std::uint16_t m_nPort = 0;
    pid_t m_nPid = 0;
    pid_t m_nChild = 0;
};

using TestSocket = int;
void closeSocket(int fd) { ::close(fd); }
int openWildcardListener(std::uint16_t& rPort) { return openSocket(true, rPort, INADDR_ANY); }
#endif

/// Sets OFFICELABS_AGENT_PORT for this process; an empty value clears it.
void setAgentPortEnv(const OUString& rValue)
{
    if (rValue.isEmpty())
        osl_clearEnvironment(u"OFFICELABS_AGENT_PORT"_ustr.pData);
    else
        osl_setEnvironment(u"OFFICELABS_AGENT_PORT"_ustr.pData, rValue.pData);
}

// What the agent's /health returns (officelabs-agent#816), trimmed to the fields that matter.
constexpr std::string_view HEALTH_OWN_PIPE
    = R"({"status":"healthy","uid":"501","uno_transport":"pipe","uno":{"pipe":"officelabs"}})";

class BundledAgentTest : public CppUnit::TestFixture
{
public:
    // GIVEN two assignments of one key WHEN parsed THEN the later wins.
    void testParseLaterWins()
    {
        std::map<std::string, std::string> m;
        parseConfig("A=1\nA=2\n", m);
        CPPUNIT_ASSERT_EQUAL(std::string("2"), m["A"]);
    }

    // GIVEN comments and blank lines WHEN parsed THEN only real keys are kept.
    void testParseSkipsCommentsAndBlanks()
    {
        std::map<std::string, std::string> m;
        parseConfig("# c\n\n   \n  # indented\nK=v\n", m);
        CPPUNIT_ASSERT_EQUAL(size_t(1), m.size());
        CPPUNIT_ASSERT_EQUAL(std::string("v"), m["K"]);
    }

    // GIVEN invalid keys and a line without '=' WHEN parsed THEN they are ignored.
    void testParseRejectsBadKeys()
    {
        std::map<std::string, std::string> m;
        parseConfig("1BAD=x\nBAD-KEY=y\n=z\nnoequals\nOK_1=fine\n", m);
        CPPUNIT_ASSERT_EQUAL(size_t(1), m.size());
        CPPUNIT_ASSERT_EQUAL(std::string("fine"), m["OK_1"]);
    }

    // GIVEN CRLF line endings WHEN parsed THEN values carry no '\r'.
    void testParseCrlf()
    {
        std::map<std::string, std::string> m;
        parseConfig("A=1\r\nB=two words\r\n", m);
        CPPUNIT_ASSERT_EQUAL(std::string("1"), m["A"]);
        CPPUNIT_ASSERT_EQUAL(std::string("two words"), m["B"]);
    }

    // GIVEN whitespace around key and value start WHEN parsed THEN they are trimmed;
    // a value may itself contain '='.
    void testParseTrimsAndKeepsEqualsInValue()
    {
        std::map<std::string, std::string> m;
        parseConfig("  KEY  =  a=b  \n", m);
        CPPUNIT_ASSERT_EQUAL(std::string("a=b"), m["KEY"]);
    }

    // GIVEN existing entries in io WHEN parsed THEN a later file overrides them.
    void testParseOverridesExisting()
    {
        std::map<std::string, std::string> m{ { "A", "old" }, { "B", "keep" } };
        parseConfig("A=new\n", m);
        CPPUNIT_ASSERT_EQUAL(std::string("new"), m["A"]);
        CPPUNIT_ASSERT_EQUAL(std::string("keep"), m["B"]);
    }

    // GIVEN no config WHEN the env is built THEN the launcher defaults are present.
    void testEnvDefaults()
    {
        auto e = buildEnv({});
        CPPUNIT_ASSERT(has(e, "LLM_COMPLETION_MODEL=officelabs-inline"));
        CPPUNIT_ASSERT(has(e, "OFFICELABS_CHANNEL=production"));
        CPPUNIT_ASSERT(has(e, "SKIP_UNO=1"));
        CPPUNIT_ASSERT(has(e, "PATH=/usr/bin:/bin"));
    }

    // GIVEN a user config selecting the dev channel (staff switch, #351) WHEN the
    // env is built THEN it replaces the production default and is not duplicated.
    void testEnvConfigOverrides()
    {
        auto e = buildEnv({ { "OFFICELABS_CHANNEL", "development" },
                            { "OFFICELABS_API_URL", "https://x" } });
        CPPUNIT_ASSERT(has(e, "OFFICELABS_CHANNEL=development"));
        CPPUNIT_ASSERT(!has(e, "OFFICELABS_CHANNEL=production"));
        CPPUNIT_ASSERT(has(e, "OFFICELABS_API_URL=https://x"));
        CPPUNIT_ASSERT_EQUAL(1, int(std::count_if(e.begin(), e.end(), [](const std::string& s) {
                                 return s.rfind("OFFICELABS_CHANNEL=", 0) == 0;
                             })));
    }

    // GIVEN /health from a healthy pipe agent reporting this user's uid
    // WHEN checked for reuse THEN it is reusable (project#360).
    void testHealthOwnPipeAgentReusable()
    {
        CPPUNIT_ASSERT(isReusableAgentHealth(HEALTH_OWN_PIPE, "501"));
    }

    // GIVEN /health from another user's agent WHEN checked THEN not reusable.
    void testHealthOtherUserRefused()
    {
        CPPUNIT_ASSERT(!isReusableAgentHealth(HEALTH_OWN_PIPE, "502"));
    }

    // GIVEN a uid that only shares a prefix with ours WHEN checked THEN not reusable:
    // the comparison is the whole string.
    void testHealthUidPrefixRefused()
    {
        CPPUNIT_ASSERT(!isReusableAgentHealth(HEALTH_OWN_PIPE, "50"));
    }

    // GIVEN /health from a pre-#360 agent (no uid, no transport) WHEN checked
    // THEN not reusable.
    void testHealthOldTcpAgentRefused()
    {
        CPPUNIT_ASSERT(!isReusableAgentHealth(R"({"status":"healthy","uno":{"status":"dead"}})",
                                              "501"));
    }

    // GIVEN an agent that could not read its own identity (uid null) WHEN checked
    // THEN not reusable.
    void testHealthNullUidRefused()
    {
        CPPUNIT_ASSERT(!isReusableAgentHealth(
            R"({"status":"healthy","uid":null,"uno_transport":"pipe"})", "501"));
    }

    // GIVEN an agent on a transport other than the pipe WHEN checked THEN not reusable.
    void testHealthOtherTransportRefused()
    {
        CPPUNIT_ASSERT(!isReusableAgentHealth(
            R"({"status":"healthy","uid":"501","uno_transport":"socket"})", "501"));
    }

    // GIVEN a status other than healthy WHEN checked THEN not reusable.
    void testHealthUnhealthyRefused()
    {
        CPPUNIT_ASSERT(!isReusableAgentHealth(
            R"({"status":"degraded","uid":"501","uno_transport":"pipe"})", "501"));
    }

    // GIVEN the uid only inside a nested object WHEN checked THEN not reusable:
    // only the top-level field counts.
    void testHealthNestedUidRefused()
    {
        CPPUNIT_ASSERT(!isReusableAgentHealth(
            R"({"status":"healthy","uno_transport":"pipe","uno":{"uid":"501"}})", "501"));
    }

    // GIVEN a body that is not JSON (it merely contains the words) WHEN checked
    // THEN not reusable.
    void testHealthNotJsonRefused()
    {
        CPPUNIT_ASSERT(!isReusableAgentHealth("healthy uid 501 pipe", "501"));
    }

    // GIVEN an empty own identity WHEN checked against a body with an empty uid
    // THEN not reusable: an unknown identity never matches.
    void testHealthEmptyIdentityRefused()
    {
        CPPUNIT_ASSERT(!isReusableAgentHealth(
            R"({"status":"healthy","uid":"","uno_transport":"pipe"})", ""));
    }

#ifdef MACOSX
    // GIVEN this process listening on a loopback port WHEN asked whether our uid
    // owns that listener THEN yes (project#360, Fable D7).
    void testListenerOwnedBySelf()
    {
        std::uint16_t nPort = 0;
        const int fd = openSocket(true, nPort);
        const bool bOwned = isListenerOwnedBy(nPort, ::getuid());
        ::close(fd);
        CPPUNIT_ASSERT(bOwned);
    }

    // GIVEN this process listening on a loopback port, and uid 0, which owns running
    // processes (launchd) but not this listener WHEN asked whether uid 0 owns it
    // THEN no. A uid with no processes would pass without ever reaching the socket
    // scan.
    void testListenerNotOwnedByOtherUid()
    {
        CPPUNIT_ASSERT(::getuid() != 0);
        CPPUNIT_ASSERT(::proc_listpids(PROC_UID_ONLY, 0, nullptr, 0) > 0);
        std::uint16_t nPort = 0;
        const int fd = openSocket(true, nPort);
        const bool bOwned = isListenerOwnedBy(nPort, 0);
        ::close(fd);
        CPPUNIT_ASSERT(!bOwned);
    }

    // GIVEN a socket bound to a port but not listening WHEN asked THEN no listener.
    void testBoundNotListeningIsNotOwnedListener()
    {
        std::uint16_t nPort = 0;
        const int fd = openSocket(false, nPort);
        const bool bOwned = isListenerOwnedBy(nPort, ::getuid());
        ::close(fd);
        CPPUNIT_ASSERT(!bOwned);
    }

    // GIVEN this process listening on the wildcard address WHEN asked whether our
    // uid owns a 127.0.0.1 listener THEN no: the bundled agent binds 127.0.0.1, and
    // a wildcard bind can be shared with another uid through SO_REUSEPORT.
    void testWildcardListenerRefused()
    {
        std::uint16_t nPort = 0;
        const int fd = openSocket(true, nPort, INADDR_ANY);
        const bool bOwned = isListenerOwnedBy(nPort, ::getuid());
        ::close(fd);
        CPPUNIT_ASSERT(!bOwned);
    }

    // GIVEN our own loopback listener whose /health is a healthy agent of this uid on
    // a transport other than the pipe WHEN asked whether it is reusable THEN no.
    void testReusableAgentNonPipeHealthRefused()
    {
        const std::string aUid = std::to_string(::getuid());
        CPPUNIT_ASSERT(claimWithHealth(R"({"status":"healthy","uid":")" + aUid
                                       + R"(","uno_transport":"socket"})")
                       == PortDecision::Blocked);
    }

    // GIVEN our own loopback listener whose /health is this uid's healthy pipe agent
    // WHEN asked whether it is reusable THEN yes.
    void testReusableAgentOwnPipeHealthAccepted()
    {
        const std::string aUid = std::to_string(::getuid());
        CPPUNIT_ASSERT(claimWithHealth(R"({"status":"healthy","uid":")" + aUid
                                       + R"(","uno_transport":"pipe"})")
                       == PortDecision::Reuse);
    }

    // GIVEN a config that names another process WHEN the env is built THEN the agent is
    // told this process, once.
    void testEnvNamesThisProcess()
    {
        const auto e = buildEnv({ { "OFFICELABS_APP_PID", "1" } });
        CPPUNIT_ASSERT(has(e, "OFFICELABS_APP_PID=" + std::to_string(::getpid())));
        CPPUNIT_ASSERT(!has(e, "OFFICELABS_APP_PID=1"));
    }

    // GIVEN nothing on the port WHEN the app claims it THEN Spawn.
    void testClaimFreePortSpawns()
    {
        std::uint16_t nPort = 0;
        ::close(openSocket(false, nPort));
        CPPUNIT_ASSERT(BundledAgent::claimPort(nPort, "/nowhere") == PortDecision::Spawn);
    }

    // GIVEN a listener on the wildcard address WHEN the app claims the port THEN Blocked.
    void testClaimWildcardListenerBlocked()
    {
        std::uint16_t nPort = 0;
        const int fd = openSocket(true, nPort, INADDR_ANY);
        const PortDecision eDecision = BundledAgent::claimPort(nPort, "/nowhere");
        ::close(fd);
        CPPUNIT_ASSERT(eDecision == PortDecision::Blocked);
    }

    // GIVEN an agent of another version that was started by hand, not from an app
    // WHEN the app claims the port THEN Reuse, and it keeps running.
    void testClaimAgentStartedByHandReused()
    {
        FakeAgent aAgent;
        const std::string aServices = aAgent.services("New", "2222");
        aAgent.start(aAgent.perl(), "1111");
        CPPUNIT_ASSERT(BundledAgent::claimPort(aAgent.port(), aServices) == PortDecision::Reuse);
        CPPUNIT_ASSERT(aAgent.runs());
    }

    // GIVEN the agent of this installation and version, whose app still runs
    // WHEN the app claims the port THEN Reuse, and it keeps running.
    void testClaimOwnAgentReused()
    {
        FakeAgent aAgent;
        const std::string aServices = aAgent.services("New", "2222");
        aAgent.start(aServices + "/python/bin/python3", "2222");
        CPPUNIT_ASSERT(BundledAgent::claimPort(aAgent.port(), aServices) == PortDecision::Reuse);
        CPPUNIT_ASSERT(aAgent.runs());
    }

    // GIVEN the agent of this installation from before an update WHEN the app claims the
    // port THEN Spawn, and the old agent is gone.
    void testClaimOlderVersionEnded()
    {
        FakeAgent aAgent;
        const std::string aServices = aAgent.services("New", "2222");
        aAgent.start(aServices + "/python/bin/python3", "1111");
        CPPUNIT_ASSERT(BundledAgent::claimPort(aAgent.port(), aServices) == PortDecision::Spawn);
        CPPUNIT_ASSERT(!aAgent.runs());
    }

    // GIVEN an app without a readable version WHEN it claims the port THEN Spawn: an
    // unknown version is never taken for the same one.
    void testClaimWithoutOwnVersionEnded()
    {
        FakeAgent aAgent;
        const std::string aServices = aAgent.services("New", "");
        aAgent.start(aServices + "/python/bin/python3", "");
        CPPUNIT_ASSERT(BundledAgent::claimPort(aAgent.port(), aServices) == PortDecision::Spawn);
        CPPUNIT_ASSERT(!aAgent.runs());
    }

    // GIVEN the agent of another installation with the same version WHEN the app claims
    // the port THEN Spawn, and that agent is gone.
    void testClaimOtherInstallationEnded()
    {
        FakeAgent aAgent;
        const std::string aOther = aAgent.services("Old", "2222");
        aAgent.start(aOther + "/python/bin/python3", "2222");
        CPPUNIT_ASSERT(BundledAgent::claimPort(aAgent.port(), aAgent.services("New", "2222"))
                       == PortDecision::Spawn);
        CPPUNIT_ASSERT(!aAgent.runs());
    }

    // GIVEN the agent of this installation and version, whose app is gone WHEN the app
    // claims the port THEN Spawn, and it is gone: it was about to end itself.
    void testClaimAgentOfCrashedAppEnded()
    {
        FakeAgent aAgent;
        const std::string aServices = aAgent.services("New", "2222");
        aAgent.start(aServices + "/python/bin/python3", "2222", true);
        CPPUNIT_ASSERT(BundledAgent::claimPort(aAgent.port(), aServices) == PortDecision::Spawn);
        CPPUNIT_ASSERT(!aAgent.runs());
    }

    // GIVEN an older agent that ignores SIGTERM and has a child WHEN the app claims the
    // port THEN Spawn, and both are gone.
    void testClaimStubbornAgentEndedWithChild()
    {
        FakeAgent aAgent(nullptr, "stubborn");
        const std::string aServices = aAgent.services("New", "2222");
        aAgent.start(aServices + "/python/bin/python3", "1111");
        CPPUNIT_ASSERT(aAgent.childRuns());
        CPPUNIT_ASSERT(BundledAgent::claimPort(aAgent.port(), aServices) == PortDecision::Spawn);
        CPPUNIT_ASSERT(!aAgent.runs());
        CPPUNIT_ASSERT(!aAgent.childRuns());
    }

    // GIVEN an older agent that refuses this user's session token WHEN the app claims the
    // port THEN Blocked, and it keeps running.
    void testClaimAgentWithOtherTokenLeftAlone()
    {
        FakeAgent aAgent("another-token");
        const std::string aServices = aAgent.services("New", "2222");
        aAgent.start(aServices + "/python/bin/python3", "1111");
        CPPUNIT_ASSERT(BundledAgent::claimPort(aAgent.port(), aServices) == PortDecision::Blocked);
        CPPUNIT_ASSERT(aAgent.runs());
    }

    // GIVEN a program that answers without any token WHEN the app claims the port
    // THEN Blocked, and it keeps running: it is not our agent.
    void testClaimProgramWithoutTokenCheckLeftAlone()
    {
        FakeAgent aAgent("any");
        const std::string aServices = aAgent.services("New", "2222");
        aAgent.start(aServices + "/python/bin/python3", "1111");
        CPPUNIT_ASSERT(BundledAgent::claimPort(aAgent.port(), aServices) == PortDecision::Blocked);
        CPPUNIT_ASSERT(aAgent.runs());
    }
#elif defined _WIN32
    // GIVEN this process listening on 127.0.0.1 WHEN asked whether this user owns
    // that listener THEN yes (project#449).
    void testWinListenerOwnedBySelf()
    {
        std::vector<unsigned char> aSid;
        std::uint16_t nPort = 0;
        const SOCKET s = openSocket(true, nPort);
        const bool bOwned = isListenerOwnedBy(nPort, currentUserSid(aSid));
        closeSocket(s);
        CPPUNIT_ASSERT(bOwned);
    }

    // GIVEN this process listening on ::1 WHEN asked THEN yes: IPv6 loopback counts.
    void testWinIpv6LoopbackListenerOwnedBySelf()
    {
        std::vector<unsigned char> aSid;
        std::uint16_t nPort = 0;
        const SOCKET s = openSocket(true, nPort, false, true);
        const bool bOwned = isListenerOwnedBy(nPort, currentUserSid(aSid));
        closeSocket(s);
        CPPUNIT_ASSERT(bOwned);
    }

    // GIVEN this process listening on 127.0.0.1 WHEN asked whether LocalSystem owns it
    // THEN no: the SID of the holding process is compared, not just the row's presence.
    void testWinListenerNotOwnedByOtherSid()
    {
        BYTE aSystem[SECURITY_MAX_SID_SIZE];
        DWORD nSize = sizeof aSystem;
        CPPUNIT_ASSERT(::CreateWellKnownSid(WinLocalSystemSid, nullptr, aSystem, &nSize));
        std::uint16_t nPort = 0;
        const SOCKET s = openSocket(true, nPort);
        const bool bOwned = isListenerOwnedBy(nPort, aSystem);
        closeSocket(s);
        CPPUNIT_ASSERT(!bOwned);
    }

    // GIVEN a socket bound to 127.0.0.1 but not listening WHEN asked THEN no listener.
    void testWinBoundNotListeningIsNotOwnedListener()
    {
        std::vector<unsigned char> aSid;
        std::uint16_t nPort = 0;
        const SOCKET s = openSocket(false, nPort);
        const bool bOwned = isListenerOwnedBy(nPort, currentUserSid(aSid));
        closeSocket(s);
        CPPUNIT_ASSERT(!bOwned);
    }

    // GIVEN this process listening on the IPv4 wildcard WHEN asked THEN no.
    void testWinWildcardListenerRefused()
    {
        std::vector<unsigned char> aSid;
        std::uint16_t nPort = 0;
        const SOCKET s = openWildcardListener(nPort);
        const bool bOwned = isListenerOwnedBy(nPort, currentUserSid(aSid));
        closeSocket(s);
        CPPUNIT_ASSERT(!bOwned);
    }

    // GIVEN our 127.0.0.1 listener AND a second listener on the IPv6 wildcard of the
    // same port WHEN asked THEN no: every listener on the port must be on loopback,
    // so a squatter on [::]:port cannot sit beside our agent.
    void testWinLoopbackBesideIpv6WildcardRefused()
    {
        std::vector<unsigned char> aSid;
        std::uint16_t nPort = 0;
        const SOCKET s4 = openSocket(true, nPort);
        const SOCKET s6 = openSocket(true, nPort, true, true);
        const bool bOwned = isListenerOwnedBy(nPort, currentUserSid(aSid));
        closeSocket(s6);
        closeSocket(s4);
        CPPUNIT_ASSERT(!bOwned);
    }
#endif

    CPPUNIT_TEST_SUITE(BundledAgentTest);
    CPPUNIT_TEST(testParseLaterWins);
    CPPUNIT_TEST(testParseSkipsCommentsAndBlanks);
    CPPUNIT_TEST(testParseRejectsBadKeys);
    CPPUNIT_TEST(testParseCrlf);
    CPPUNIT_TEST(testParseTrimsAndKeepsEqualsInValue);
    CPPUNIT_TEST(testParseOverridesExisting);
    CPPUNIT_TEST(testEnvDefaults);
    CPPUNIT_TEST(testEnvConfigOverrides);
    CPPUNIT_TEST(testHealthOwnPipeAgentReusable);
    CPPUNIT_TEST(testHealthOtherUserRefused);
    CPPUNIT_TEST(testHealthUidPrefixRefused);
    CPPUNIT_TEST(testHealthOldTcpAgentRefused);
    CPPUNIT_TEST(testHealthNullUidRefused);
    CPPUNIT_TEST(testHealthOtherTransportRefused);
    CPPUNIT_TEST(testHealthUnhealthyRefused);
    CPPUNIT_TEST(testHealthNestedUidRefused);
    CPPUNIT_TEST(testHealthNotJsonRefused);
    CPPUNIT_TEST(testHealthEmptyIdentityRefused);
#ifdef MACOSX
    CPPUNIT_TEST(testListenerOwnedBySelf);
    CPPUNIT_TEST(testListenerNotOwnedByOtherUid);
    CPPUNIT_TEST(testBoundNotListeningIsNotOwnedListener);
    CPPUNIT_TEST(testWildcardListenerRefused);
    CPPUNIT_TEST(testReusableAgentNonPipeHealthRefused);
    CPPUNIT_TEST(testReusableAgentOwnPipeHealthAccepted);
    CPPUNIT_TEST(testEnvNamesThisProcess);
    CPPUNIT_TEST(testClaimFreePortSpawns);
    CPPUNIT_TEST(testClaimWildcardListenerBlocked);
    CPPUNIT_TEST(testClaimAgentStartedByHandReused);
    CPPUNIT_TEST(testClaimOwnAgentReused);
    CPPUNIT_TEST(testClaimOlderVersionEnded);
    CPPUNIT_TEST(testClaimWithoutOwnVersionEnded);
    CPPUNIT_TEST(testClaimOtherInstallationEnded);
    CPPUNIT_TEST(testClaimAgentOfCrashedAppEnded);
    CPPUNIT_TEST(testClaimStubbornAgentEndedWithChild);
    CPPUNIT_TEST(testClaimAgentWithOtherTokenLeftAlone);
    CPPUNIT_TEST(testClaimProgramWithoutTokenCheckLeftAlone);
#elif defined _WIN32
    CPPUNIT_TEST(testWinListenerOwnedBySelf);
    CPPUNIT_TEST(testWinIpv6LoopbackListenerOwnedBySelf);
    CPPUNIT_TEST(testWinListenerNotOwnedByOtherSid);
    CPPUNIT_TEST(testWinBoundNotListeningIsNotOwnedListener);
    CPPUNIT_TEST(testWinWildcardListenerRefused);
    CPPUNIT_TEST(testWinLoopbackBesideIpv6WildcardRefused);
#endif
    CPPUNIT_TEST_SUITE_END();
};

/// The decision ensureStarted() publishes, and what the host and the CEF views may
/// send while it stands (project#449). Each test starts and ends at Unknown.
class AgentTrustTest : public CppUnit::TestFixture
{
public:
    void setUp() override
    {
        BundledAgent::setStateForTesting(BundledAgent::State::Unknown);
        setAgentPortEnv(u""_ustr);
    }
    void tearDown() override
    {
        BundledAgent::setStateForTesting(BundledAgent::State::Unknown);
        setAgentPortEnv(u""_ustr);
    }

#if defined MACOSX || defined _WIN32
    // GIVEN ensureStarted spawned our own agent AND this uid holds the 127.0.0.1
    // listener WHEN trust is asked THEN trusted.
    void testSpawnOwnListenerTrusted()
    {
        std::uint16_t nPort = 0;
        const TestSocket fd = openSocket(true, nPort);
        BundledAgent::setStateForTesting(BundledAgent::State::Spawn);
        const bool bTrusted = BundledAgent::isAgentTrustedOn(nPort);
        closeSocket(fd);
        CPPUNIT_ASSERT(bTrusted);
    }

    // GIVEN Reuse AND this uid holds the 127.0.0.1 listener WHEN trust is asked
    // THEN trusted.
    void testReuseOwnListenerTrusted()
    {
        std::uint16_t nPort = 0;
        const TestSocket fd = openSocket(true, nPort);
        BundledAgent::setStateForTesting(BundledAgent::State::Reuse);
        const bool bTrusted = BundledAgent::isAgentTrustedOn(nPort);
        closeSocket(fd);
        CPPUNIT_ASSERT(bTrusted);
    }

    // GIVEN Spawn but no listener of this uid on the port (our agent lost the bind to
    // a squatter, or has not bound yet) WHEN trust is asked THEN untrusted.
    void testSpawnWithoutOwnListenerUntrusted()
    {
        std::uint16_t nPort = 0;
        const TestSocket fd = openSocket(false, nPort);
        BundledAgent::setStateForTesting(BundledAgent::State::Spawn);
        const bool bTrusted = BundledAgent::isAgentTrustedOn(nPort);
        closeSocket(fd);
        CPPUNIT_ASSERT(!bTrusted);
    }

    // GIVEN Reuse and this uid's listener on the wildcard address WHEN trust is asked
    // THEN untrusted (another uid may share a wildcard bind).
    void testReuseWildcardListenerUntrusted()
    {
        std::uint16_t nPort = 0;
        const TestSocket fd = openWildcardListener(nPort);
        BundledAgent::setStateForTesting(BundledAgent::State::Reuse);
        const bool bTrusted = BundledAgent::isAgentTrustedOn(nPort);
        closeSocket(fd);
        CPPUNIT_ASSERT(!bTrusted);
    }

    // GIVEN Spawn was trusted on a port AND our listener then went away WHEN trust is
    // asked again after the 1 s cache THEN untrusted.
    void testTrustLapsesWhenListenerGoes()
    {
        std::uint16_t nPort = 0;
        const TestSocket fd = openSocket(true, nPort);
        BundledAgent::setStateForTesting(BundledAgent::State::Spawn);
        CPPUNIT_ASSERT(BundledAgent::isAgentTrustedOn(nPort));
        closeSocket(fd);
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        CPPUNIT_ASSERT(!BundledAgent::isAgentTrustedOn(nPort));
    }

    // GIVEN Blocked AND this uid holds the listener WHEN trust is asked THEN untrusted:
    // the decision overrides ownership.
    void testBlockedOwnListenerUntrusted()
    {
        std::uint16_t nPort = 0;
        const TestSocket fd = openSocket(true, nPort);
        BundledAgent::setStateForTesting(BundledAgent::State::Blocked);
        const bool bTrusted = BundledAgent::isAgentTrustedOn(nPort);
        closeSocket(fd);
        CPPUNIT_ASSERT(!bTrusted);
    }

#ifdef MACOSX
    // GIVEN no decision yet WHEN trust is asked THEN untrusted (fail closed).
    void testUnknownUntrusted()
    {
        CPPUNIT_ASSERT(!BundledAgent::isAgentTrusted());
    }

    // GIVEN Unknown WHEN a WebView requests the agent THEN the request is refused.
    void testUnknownRefusesAgentRequest()
    {
        CPPUNIT_ASSERT(BundledAgent::refusesRequestTo("http://127.0.0.1:8766/health"));
    }
#else
    // GIVEN Windows, where ensureStarted() decides nothing, AND this user's 127.0.0.1
    // listener WHEN trust is asked THEN trusted: the live check alone decides.
    void testUnknownOwnListenerTrusted()
    {
        std::uint16_t nPort = 0;
        const TestSocket fd = openSocket(true, nPort);
        const bool bTrusted = BundledAgent::isAgentTrustedOn(nPort);
        closeSocket(fd);
        CPPUNIT_ASSERT(bTrusted);
    }

    // GIVEN Windows, Unknown AND no listener on the port (a soffice.exe started
    // without the launcher) WHEN trust is asked THEN untrusted (fail closed).
    void testUnknownWithoutListenerUntrusted()
    {
        std::uint16_t nPort = 0;
        const TestSocket fd = openSocket(false, nPort);
        const bool bTrusted = BundledAgent::isAgentTrustedOn(nPort);
        closeSocket(fd);
        CPPUNIT_ASSERT(!bTrusted);
    }
#endif

    // GIVEN port A trusted and cached AND port B with no listener WHEN trust is asked
    // for B within the cache's 1 s THEN untrusted: the cache answers only for A
    // (fork#121 review, LOW 1).
    void testCachedPortDoesNotTrustAnother()
    {
        std::uint16_t nPortA = 0;
        const TestSocket fdA = openSocket(true, nPortA);
        std::uint16_t nPortB = 0;
        const TestSocket fdB = openSocket(false, nPortB);
        BundledAgent::setStateForTesting(BundledAgent::State::Spawn);
        CPPUNIT_ASSERT(BundledAgent::isAgentTrustedOn(nPortA));
        const bool bTrustedB = BundledAgent::isAgentTrustedOn(nPortB);
        closeSocket(fdB);
        closeSocket(fdA);
        CPPUNIT_ASSERT(!bTrustedB);
    }

    // GIVEN :8766 is held by something else WHEN trust is asked THEN untrusted.
    void testBlockedUntrusted()
    {
        BundledAgent::setStateForTesting(BundledAgent::State::Blocked);
        CPPUNIT_ASSERT(!BundledAgent::isAgentTrusted());
    }

    // GIVEN Blocked WHEN a WebView requests the agent THEN the request is refused.
    void testBlockedRefusesAgentRequest()
    {
        BundledAgent::setStateForTesting(BundledAgent::State::Blocked);
        CPPUNIT_ASSERT(BundledAgent::refusesRequestTo("http://localhost:8766/auth/status"));
    }

    // GIVEN OFFICELABS_AGENT_PORT=8786 AND Blocked WHEN a WebView requests :8786 THEN
    // the request is refused: the gate guards the port AgentHttp uses (LOW 2).
    void testOverriddenAgentPortRefused()
    {
        setAgentPortEnv(u"8786"_ustr);
        BundledAgent::setStateForTesting(BundledAgent::State::Blocked);
        CPPUNIT_ASSERT(BundledAgent::refusesRequestTo("http://127.0.0.1:8786/health"));
    }

    // GIVEN Blocked WHEN a WebView requests the cloud THEN that request may proceed.
    void testBlockedAllowsOtherRequest()
    {
        BundledAgent::setStateForTesting(BundledAgent::State::Blocked);
        CPPUNIT_ASSERT(!BundledAgent::refusesRequestTo("https://api.officelabs.tech/api/me"));
    }
#else
    // GIVEN Blocked on a platform with no live owner check (neither macOS nor
    // Windows) WHEN trust is asked THEN trusted.
    void testTrustedOffMac()
    {
        BundledAgent::setStateForTesting(BundledAgent::State::Blocked);
        CPPUNIT_ASSERT(BundledAgent::isAgentTrusted());
    }
#endif

    // GIVEN the agent on 127.0.0.1 WHEN classified THEN it is the agent port.
    void testAgentUrlIpv4()
    {
        CPPUNIT_ASSERT(BundledAgent::isAgentPortUrl("http://127.0.0.1:8766/auth/status"));
    }

    // GIVEN the agent addressed as localhost WHEN classified THEN it is the agent port.
    void testAgentUrlLocalhost()
    {
        CPPUNIT_ASSERT(BundledAgent::isAgentPortUrl("http://localhost:8766/models"));
    }

    // GIVEN the agent addressed over IPv6 loopback WHEN classified THEN it is the agent port.
    void testAgentUrlIpv6()
    {
        CPPUNIT_ASSERT(BundledAgent::isAgentPortUrl("http://[::1]:8766/health"));
    }

    // GIVEN a name that resolves to loopback WHEN classified THEN it is the agent port:
    // the port decides, because names that resolve to 127.0.0.1 cannot be listed.
    void testAgentUrlAnyHostName()
    {
        CPPUNIT_ASSERT(BundledAgent::isAgentPortUrl("http://agent.localhost:8766/"));
    }

    // GIVEN a WebSocket to the agent WHEN classified THEN it is the agent port.
    void testAgentUrlWebSocket()
    {
        CPPUNIT_ASSERT(BundledAgent::isAgentPortUrl("ws://127.0.0.1:8766/ws"));
    }

    // GIVEN no path after the port WHEN classified THEN it is the agent port.
    void testAgentUrlNoPath()
    {
        CPPUNIT_ASSERT(BundledAgent::isAgentPortUrl("http://127.0.0.1:8766"));
    }

    // GIVEN the Vite dev server WHEN classified THEN it is not the agent port.
    void testDevServerUrlNotAgent()
    {
        CPPUNIT_ASSERT(!BundledAgent::isAgentPortUrl("http://localhost:5173/index.html"));
    }

    // GIVEN loopback with the scheme's default port WHEN classified THEN not the agent port.
    void testDefaultPortNotAgent()
    {
        CPPUNIT_ASSERT(!BundledAgent::isAgentPortUrl("http://127.0.0.1/health"));
    }

    // GIVEN a port that only starts with 8766 WHEN classified THEN not the agent port.
    void testLongerPortNotAgent()
    {
        CPPUNIT_ASSERT(!BundledAgent::isAgentPortUrl("http://127.0.0.1:87660/"));
    }

    // GIVEN :8766 only in the path WHEN classified THEN not the agent port.
    void testPortInPathNotAgent()
    {
        CPPUNIT_ASSERT(!BundledAgent::isAgentPortUrl("https://api.officelabs.tech/x:8766"));
    }

    // GIVEN the bundled UI file WHEN classified THEN not the agent port.
    void testFileUrlNotAgent()
    {
        CPPUNIT_ASSERT(!BundledAgent::isAgentPortUrl(
            "file:///Applications/OfficeLabs.app/Contents/program/officelabs-ui/index.html"));
    }

    // GIVEN OFFICELABS_AGENT_PORT=8786 WHEN :8786 is classified THEN it is the agent port.
    void testOverriddenPortUrlIsAgent()
    {
        setAgentPortEnv(u"8786"_ustr);
        CPPUNIT_ASSERT(BundledAgent::isAgentPortUrl("http://127.0.0.1:8786/health"));
    }

    // GIVEN OFFICELABS_AGENT_PORT=8786 WHEN :8766 is classified THEN not the agent port.
    void testDefaultAgentPortNotAgentWhenOverridden()
    {
        setAgentPortEnv(u"8786"_ustr);
        CPPUNIT_ASSERT(!BundledAgent::isAgentPortUrl("http://127.0.0.1:8766/health"));
    }

    CPPUNIT_TEST_SUITE(AgentTrustTest);
#if defined MACOSX || defined _WIN32
    CPPUNIT_TEST(testSpawnOwnListenerTrusted);
    CPPUNIT_TEST(testReuseOwnListenerTrusted);
    CPPUNIT_TEST(testSpawnWithoutOwnListenerUntrusted);
    CPPUNIT_TEST(testReuseWildcardListenerUntrusted);
    CPPUNIT_TEST(testTrustLapsesWhenListenerGoes);
    CPPUNIT_TEST(testBlockedOwnListenerUntrusted);
#ifdef MACOSX
    CPPUNIT_TEST(testUnknownUntrusted);
    CPPUNIT_TEST(testUnknownRefusesAgentRequest);
#else
    CPPUNIT_TEST(testUnknownOwnListenerTrusted);
    CPPUNIT_TEST(testUnknownWithoutListenerUntrusted);
#endif
    CPPUNIT_TEST(testCachedPortDoesNotTrustAnother);
    CPPUNIT_TEST(testBlockedUntrusted);
    CPPUNIT_TEST(testBlockedRefusesAgentRequest);
    CPPUNIT_TEST(testOverriddenAgentPortRefused);
    CPPUNIT_TEST(testBlockedAllowsOtherRequest);
#else
    CPPUNIT_TEST(testTrustedOffMac);
#endif
    CPPUNIT_TEST(testAgentUrlIpv4);
    CPPUNIT_TEST(testAgentUrlLocalhost);
    CPPUNIT_TEST(testAgentUrlIpv6);
    CPPUNIT_TEST(testAgentUrlAnyHostName);
    CPPUNIT_TEST(testAgentUrlWebSocket);
    CPPUNIT_TEST(testAgentUrlNoPath);
    CPPUNIT_TEST(testDevServerUrlNotAgent);
    CPPUNIT_TEST(testDefaultPortNotAgent);
    CPPUNIT_TEST(testLongerPortNotAgent);
    CPPUNIT_TEST(testPortInPathNotAgent);
    CPPUNIT_TEST(testFileUrlNotAgent);
    CPPUNIT_TEST(testOverriddenPortUrlIsAgent);
    CPPUNIT_TEST(testDefaultAgentPortNotAgentWhenOverridden);
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(BundledAgentTest);
CPPUNIT_TEST_SUITE_REGISTRATION(AgentTrustTest);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
