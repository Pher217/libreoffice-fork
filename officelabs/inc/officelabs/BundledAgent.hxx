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
    Reuse,   ///< port held by this user's OfficeLabs pipe agent: use it, never kill it
    Blocked, ///< port held by anything else: leave it alone, start nothing
};

OFFICELABS_DLLPUBLIC PortDecision decide(bool portInUse, bool healthIsOfficeLabsAgent);

/// Whether a /health response body (JSON) comes from an agent this process may
/// reuse (project#360): top-level "status" is "healthy", "uno_transport" is
/// "pipe", and "uid" equals ownIdentity as a whole string. ownIdentity is the uid
/// on unix, the user SID on Windows. A pre-#360 agent (no uid, TCP UNO), another
/// user's agent, a null uid, an empty identity and non-JSON are all refused.
/// The uid is self-asserted; isListenerOwnedBy is the check that does not trust it,
/// and isReusableOfficeLabsAgent runs it first.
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
#endif

/// KEY=VALUE strings for the agent process: defaults, overridden by cfg, plus
/// HOME (when set) and a minimal PATH.
OFFICELABS_DLLPUBLIC std::vector<std::string> buildEnv(const std::map<std::string, std::string>& cfg);

namespace BundledAgent {

/// What ensureStarted() decided about :8766 (project#449). Unknown until it has run.
enum class State
{
    Unknown, ///< no decision yet, or no bundled agent and no dev opt-in
    Spawn,   ///< we spawned our own agent
    Reuse,   ///< this user's pipe agent, or the explicit dev opt-in
    Blocked, ///< something else holds the port, or the spawn failed
};

/// Once per process; no-op unless running from a bundle that ships the agent.
/// Publishes its decision, which isAgentTrusted() reads. A dev instdir (no
/// officelabs-services) is Reuse only when OFFICELABS_DEV_AGENT=1, Blocked otherwise.
OFFICELABS_DLLPUBLIC void ensureStarted();

/// Whether the host may send the session token or document text to :8766. On macOS
/// only after a Spawn or Reuse decision; Unknown and Blocked are false. Off macOS
/// always true: the launcher decides there before soffice starts (project#452).
OFFICELABS_DLLPUBLIC bool isAgentTrusted();

/// Whether rUrl (scheme://authority...) names port 8766, the agent's port, whatever the
/// host: a name that resolves to loopback reaches the same listener as 127.0.0.1.
OFFICELABS_DLLPUBLIC bool isAgentPortUrl(std::string_view rUrl);

/// Whether a WebView request to rUrl must be cancelled: it is for the agent port and
/// the agent is not trusted.
OFFICELABS_DLLPUBLIC bool refusesRequestTo(std::string_view rUrl);

/// TEST ONLY: overrides the published decision. Production code never calls this.
OFFICELABS_DLLPUBLIC void setStateForTesting(State eState);

/// Stops the agent only if ensureStarted() spawned it. Idempotent.
OFFICELABS_DLLPUBLIC void stop();

#ifdef MACOSX
/// Whether the agent listening on 127.0.0.1:nPort may be reused (project#360): this
/// uid holds the listener (isListenerOwnedBy), and only then is its /health read
/// and checked with isReusableAgentHealth against this uid. ensureStarted() asks
/// about 8766.
OFFICELABS_DLLPUBLIC bool isReusableOfficeLabsAgent(std::uint16_t nPort);
#endif

} // namespace BundledAgent

} // namespace officelabs

#endif // INCLUDED_OFFICELABS_BUNDLEDAGENT_HXX

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
