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

// Off macOS isAgentTrusted() is always true (the launcher gates, project#452), so
// there is no refusal to test there.
#ifdef MACOSX

#include <officelabs/AgentHttp.hxx>
#include <officelabs/BundledAgent.hxx>

#include <cerrno>
#include <cstdlib>
#include <string>
#include <thread>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

using namespace officelabs;

namespace
{
/// A listener on 127.0.0.1, ephemeral port, standing in for whatever holds :8766.
int openListener(std::uint16_t& rPort)
{
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    CPPUNIT_ASSERT(fd >= 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CPPUNIT_ASSERT_EQUAL(0, ::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr));
    CPPUNIT_ASSERT_EQUAL(0, ::listen(fd, 4));
    socklen_t len = sizeof addr;
    CPPUNIT_ASSERT_EQUAL(0, ::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len));
    rPort = ntohs(addr.sin_port);
    return fd;
}

/// Connections the listener received and nobody accepted yet. A client that connected
/// and has gone again is still in the backlog, so this sees every connect.
int drainAccepts(int nListenFd)
{
    pollfd aPoll{ nListenFd, POLLIN, 0 };
    if (::poll(&aPoll, 1, 200) != 1)
        return 0;
    ::fcntl(nListenFd, F_SETFL, ::fcntl(nListenFd, F_GETFL) | O_NONBLOCK);
    int n = 0;
    for (int fd; (fd = ::accept(nListenFd, nullptr, nullptr)) >= 0; ++n)
        ::close(fd);
    return n;
}

/// Accepts one connection within nWaitMs, records whether it carried the session
/// header, answers 200.
void serveOne(int nListenFd, bool* pSawSessionHeader, int nWaitMs)
{
    pollfd aPoll{ nListenFd, POLLIN, 0 };
    if (::poll(&aPoll, 1, nWaitMs) != 1)
        return;
    const int fd = ::accept(nListenFd, nullptr, nullptr);
    if (fd < 0)
        return;
    std::string aRequest;
    char buf[512];
    ssize_t n;
    while (aRequest.find("\r\n\r\n") == std::string::npos
           && (n = ::recv(fd, buf, sizeof buf, 0)) > 0)
        aRequest.append(buf, static_cast<std::size_t>(n));
    *pSawSessionHeader = aRequest.find("X-OfficeLabs-Session: tok") != std::string::npos;
    const std::string aResponse = "HTTP/1.0 200 OK\r\nContent-Length: 2\r\n\r\n{}";
    ::send(fd, aResponse.data(), aResponse.size(), 0);
    ::close(fd);
}

/// httpRequest's refusal when the agent is not trusted (project#449). The request
/// goes to a listener of this test through OFFICELABS_AGENT_PORT, so a refusal that
/// still connected would show up as an accept.
class AgentHttpTrustTest : public CppUnit::TestFixture
{
    int m_nListenFd = -1;

public:
    void setUp() override
    {
        std::uint16_t nPort = 0;
        m_nListenFd = openListener(nPort);
        ::setenv("OFFICELABS_AGENT_PORT", std::to_string(nPort).c_str(), 1);
    }

    void tearDown() override
    {
        ::unsetenv("OFFICELABS_AGENT_PORT");
        ::close(m_nListenFd);
        BundledAgent::setStateForTesting(BundledAgent::State::Unknown);
    }

    // GIVEN the decision is Blocked WHEN the host sends a request with the session
    // token THEN no connection reaches the listener.
    void testBlockedOpensNoSocket()
    {
        BundledAgent::setStateForTesting(BundledAgent::State::Blocked);
        httpRequest("GET"_ostr, "/auth/status"_ostr, OString(), 1, "tok"_ostr);
        CPPUNIT_ASSERT_EQUAL(0, drainAccepts(m_nListenFd));
    }

    // GIVEN the decision is Blocked and a listener that would answer 200 WHEN the host
    // sends a request THEN it gets an error (status 0), not the listener's response.
    void testBlockedReturnsError()
    {
        BundledAgent::setStateForTesting(BundledAgent::State::Blocked);
        bool bSawHeader = false;
        std::thread aServer(serveOne, m_nListenFd, &bSawHeader, 1500);
        const AgentResponse aResp
            = httpRequest("GET"_ostr, "/auth/status"_ostr, OString(), 1, "tok"_ostr);
        aServer.join();
        CPPUNIT_ASSERT_EQUAL(0L, aResp.nStatus);
    }

    // GIVEN no decision has been made WHEN the host sends a request THEN no connection
    // reaches the listener.
    void testUnknownOpensNoSocket()
    {
        httpRequest("POST"_ostr, "/completions/"_ostr, "{}"_ostr, 1, "tok"_ostr);
        CPPUNIT_ASSERT_EQUAL(0, drainAccepts(m_nListenFd));
    }

    // GIVEN the decision is Reuse WHEN the host sends a request THEN the listener gets it
    // with the session header: the control that shows the two tests above can see a
    // connection when there is one.
    void testReuseReachesListener()
    {
        BundledAgent::setStateForTesting(BundledAgent::State::Reuse);
        bool bSawHeader = false;
        std::thread aServer(serveOne, m_nListenFd, &bSawHeader, 5000);
        httpRequest("GET"_ostr, "/auth/status"_ostr, OString(), 2, "tok"_ostr);
        aServer.join();
        CPPUNIT_ASSERT(bSawHeader);
    }

    CPPUNIT_TEST_SUITE(AgentHttpTrustTest);
    CPPUNIT_TEST(testBlockedOpensNoSocket);
    CPPUNIT_TEST(testBlockedReturnsError);
    CPPUNIT_TEST(testUnknownOpensNoSocket);
    CPPUNIT_TEST(testReuseReachesListener);
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(AgentHttpTrustTest);
}

#endif

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
