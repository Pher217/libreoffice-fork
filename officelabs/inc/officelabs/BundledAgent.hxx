/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * Starts and stops the agent shipped inside OfficeLabs.app (macOS).
 *
 * A Finder launch runs no launcher script, so nothing would start the agent
 * the sidebar talks to on 127.0.0.1:8766. When the bundle carries
 * Contents/Resources/officelabs-services, the office process spawns that agent
 * itself and stops it again on quit. Dev instdir builds have no such directory
 * and keep using scripts/launch/officelabs_mac_launcher.sh.
 */

#ifndef INCLUDED_OFFICELABS_BUNDLEDAGENT_HXX
#define INCLUDED_OFFICELABS_BUNDLEDAGENT_HXX

#include <officelabs/officelabsdllapi.h>
#include <sal/types.h>

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#ifdef MACOSX
#include <sys/types.h>
#endif

namespace officelabs {

/// Parses officelabs.config text into io. Same rules as ol_service_env in
/// officelabs_mac_launcher.sh: lines are trimmed; blank lines, '#' comments and
/// lines without '=' are skipped; KEY must match [A-Za-z_][A-Za-z0-9_]*; later
/// assignments win; a trailing '\r' is stripped.
OFFICELABS_DLLPUBLIC void parseConfig(std::string_view text, std::map<std::string, std::string>& io);

enum class PortDecision
{
    Spawn,   ///< port is free: start our own agent
    Reuse,   ///< port held by an agent this app may use: use it, never kill it
    Blocked, ///< port held by anything else: leave it alone, start nothing
};

/// Whether a /health response body (JSON) comes from an agent this process may
/// reuse (project#360): top-level "status" is "healthy", "uno_transport" is
/// "pipe", and "uid" equals ownIdentity as a whole string. ownIdentity is the uid
/// on unix, the user SID on Windows. A pre-#360 agent (no uid, TCP UNO), another
/// user's agent, a null uid, an empty identity and non-JSON are all refused.
/// The uid is self-asserted; isListenerOwnedBy is the check that does not trust it,
/// and claimPort runs it first.
OFFICELABS_DLLPUBLIC bool isReusableAgentHealth(std::string_view body,
                                                std::string_view ownIdentity);

#ifdef MACOSX
/// Whether a process running as uid holds a TCP socket that listens on IPv4 port
/// nPort at 127.0.0.1 (project#360, Fable D7). A wildcard listener does not count:
/// with SO_REUSEPORT on it, another uid may bind the wildcard on that port too, and
/// then either listener can take the connection. The bundled agent binds 127.0.0.1.
/// Read from the kernel (libproc), so unlike /health it cannot be asserted by the
/// listener.
/// Sockets of other users' processes are not visible to an unprivileged caller, so
/// a listener no process of uid holds reads as false. It is the holding process's
/// uid that counts: libproc reports no socket owner (soi_stat.vst_uid reads 0).
OFFICELABS_DLLPUBLIC bool isListenerOwnedBy(std::uint16_t nPort, uid_t uid);
#elif defined _WIN32
/// Whether every TCP listener on port nPort, IPv4 and IPv6, is bound to 127.0.0.1 or
/// ::1 and held by a process whose token user is pUserSid (a PSID), and at least one
/// exists (project#449). A wildcard or other-address listener on the port, a process
/// whose token cannot be read, or another user's process all make it false. Read
/// from GetExtendedTcpTable, so the listener cannot assert it.
OFFICELABS_DLLPUBLIC bool isListenerOwnedBy(std::uint16_t nPort, void* pUserSid);
#endif

/// The agent port: OFFICELABS_AGENT_PORT when valid, else 8766. AgentHttp, the
/// inline fetcher and the WebView gate all ask this, so they guard the same port.
OFFICELABS_DLLPUBLIC sal_uInt16 agentPort();

/// KEY=VALUE strings for the agent process: defaults, overridden by cfg, plus
/// HOME (when set), a minimal PATH and, on macOS, OFFICELABS_APP_PID: the agent
/// shuts down when that process, this one, is gone.
OFFICELABS_DLLPUBLIC std::vector<std::string> buildEnv(const std::map<std::string, std::string>& cfg);

namespace BundledAgent {

/// What ensureStarted() decided about :8766 (project#449). Unknown until it has run.
enum class State
{
    Unknown, ///< no decision yet
    Spawn,   ///< we spawned our own agent
    Reuse,   ///< this user's pipe agent, or a dev instdir's externally started agent
    Blocked, ///< something else holds the port, or the spawn failed
};

/// Once per process; no-op unless running from a bundle that ships the agent.
/// Publishes its decision, which isAgentTrusted() reads. A dev instdir (no
/// officelabs-services) is Reuse: the live owner check in isAgentTrustedOn() still
/// applies to whatever the launcher script started.
OFFICELABS_DLLPUBLIC void ensureStarted();

/// Whether the host may send the session token or document text to 127.0.0.1:nPort.
/// On macOS: the decision is Spawn or Reuse AND the kernel says this uid holds the
/// 127.0.0.1:nPort listener (isListenerOwnedBy, a positive result kept for 1 s). The
/// live check covers a squatter that bound before our spawned agent, and an agent
/// that died and was replaced. On Windows: the decision is not Blocked AND every
/// listener on nPort is this user's, on loopback (isListenerOwnedBy, same 1 s cache).
/// ensureStarted() decides nothing there, so Unknown counts: the launcher gates
/// before soffice starts (project#452), but a pinned taskbar entry or a direct
/// soffice.exe start skips it, so the live check is what holds. Elsewhere always true.
OFFICELABS_DLLPUBLIC bool isAgentTrustedOn(std::uint16_t nPort);

/// isAgentTrustedOn(agentPort()).
OFFICELABS_DLLPUBLIC bool isAgentTrusted();

/// Whether rUrl (scheme://authority...) names agentPort(), whatever the host: a name
/// that resolves to loopback reaches the same listener as 127.0.0.1.
OFFICELABS_DLLPUBLIC bool isAgentPortUrl(std::string_view rUrl);

/// Whether a WebView request to rUrl must be cancelled: it is for the agent port and
/// the agent is not trusted.
OFFICELABS_DLLPUBLIC bool refusesRequestTo(std::string_view rUrl);

/// TEST ONLY: overrides the published decision and drops the cached owner check.
/// Production code never calls this.
OFFICELABS_DLLPUBLIC void setStateForTesting(State eState);

/// Stops the agent, and what it started, only if ensureStarted() spawned it. Idempotent.
OFFICELABS_DLLPUBLIC void stop();

#ifdef MACOSX
/// Decides what this app, whose services are in rServices, does about 127.0.0.1:nPort.
/// - Free: Spawn.
/// - Held by a process of another user, or not on 127.0.0.1: Blocked.
/// - Held by an agent that no app started, as in development: Reuse when /health shows
///   this user's healthy pipe agent, else Blocked. It is never ended. An agent counts as
///   started by an app when its program is .../officelabs-services/python/bin/python3.
/// - Held by an app's agent: Reuse when it comes from rServices, has the version named in
///   officelabs-source.json there, and the app that started it still runs. Any other
///   one is ended first and the answer is Spawn, provided that it accepts this user's
///   session token and refuses a request without it. If not: Blocked.
/// ensureStarted() asks about 8766.
OFFICELABS_DLLPUBLIC PortDecision claimPort(std::uint16_t nPort, const std::string& rServices);
#endif

} // namespace BundledAgent

} // namespace officelabs

#endif // INCLUDED_OFFICELABS_BUNDLEDAGENT_HXX

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
