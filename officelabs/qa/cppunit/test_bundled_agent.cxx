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

#include <algorithm>

#ifdef MACOSX
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace officelabs;

namespace
{
bool has(const std::vector<std::string>& v, const std::string& s)
{
    return std::find(v.begin(), v.end(), s) != v.end();
}

#ifdef MACOSX
/// A TCP socket bound to 127.0.0.1 on an ephemeral port; listening when bListen.
/// Returns the fd and stores the port in rPort.
int openLoopbackSocket(bool bListen, std::uint16_t& rPort)
{
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    CPPUNIT_ASSERT(fd >= 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CPPUNIT_ASSERT_EQUAL(0, ::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr));
    if (bListen)
        CPPUNIT_ASSERT_EQUAL(0, ::listen(fd, 1));
    socklen_t len = sizeof addr;
    CPPUNIT_ASSERT_EQUAL(0, ::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len));
    rPort = ntohs(addr.sin_port);
    return fd;
}
#endif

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

    // GIVEN a free port WHEN deciding THEN Spawn.
    void testDecideFreeSpawns()
    {
        CPPUNIT_ASSERT(decide(false, false) == PortDecision::Spawn);
    }

    // GIVEN a port held by our agent WHEN deciding THEN Reuse.
    void testDecideAgentReuses()
    {
        CPPUNIT_ASSERT(decide(true, true) == PortDecision::Reuse);
    }

    // GIVEN a port held by something else WHEN deciding THEN Blocked.
    void testDecideForeignBlocked()
    {
        CPPUNIT_ASSERT(decide(true, false) == PortDecision::Blocked);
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
        const int fd = openLoopbackSocket(true, nPort);
        const bool bOwned = isListenerOwnedBy(nPort, ::getuid());
        ::close(fd);
        CPPUNIT_ASSERT(bOwned);
    }

    // GIVEN this process listening on a loopback port WHEN asked about another uid
    // THEN no.
    void testListenerNotOwnedByOtherUid()
    {
        std::uint16_t nPort = 0;
        const int fd = openLoopbackSocket(true, nPort);
        const bool bOwned = isListenerOwnedBy(nPort, ::getuid() + 1);
        ::close(fd);
        CPPUNIT_ASSERT(!bOwned);
    }

    // GIVEN a socket bound to a port but not listening WHEN asked THEN no listener.
    void testBoundNotListeningIsNotOwnedListener()
    {
        std::uint16_t nPort = 0;
        const int fd = openLoopbackSocket(false, nPort);
        const bool bOwned = isListenerOwnedBy(nPort, ::getuid());
        ::close(fd);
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
    CPPUNIT_TEST(testDecideFreeSpawns);
    CPPUNIT_TEST(testDecideAgentReuses);
    CPPUNIT_TEST(testDecideForeignBlocked);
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
#endif
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(BundledAgentTest);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
