/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#ifdef HAVE_FEATURE_CEF

#ifdef _WIN32
#include <prewin.h>
#include <windows.h>
#include <postwin.h>
#endif

#include <officelabs/BrowserStorage.hxx>

#include <include/cef_devtools_message_observer.h>
#include <include/cef_registration.h>
#include <include/cef_values.h>

#include <utility>

namespace
{
/// Waits for the answer to one DevTools call. The registration keeps it alive until then.
class ClearObserver final : public CefDevToolsMessageObserver
{
public:
    explicit ClearObserver(std::function<void(bool)> fnDone)
        : m_fnDone(std::move(fnDone))
    {
    }

    void start(const CefRefPtr<CefBrowserHost>& rHost)
    {
        CefRefPtr<CefDictionaryValue> xParams = CefDictionaryValue::Create();
        xParams->SetString("origin", "*");
        xParams->SetString("storageTypes", "local_storage");
        m_xRegistration = rHost->AddDevToolsMessageObserver(this);
        m_nMessage = rHost->ExecuteDevToolsMethod(0, "Storage.clearDataForOrigin", xParams);
        // A refusal can arrive before the number of the call is known.
        if (m_nMessage == 0 || m_nMessage == m_nEarlyFailure)
            finish(false);
    }

    void OnDevToolsMethodResult(CefRefPtr<CefBrowser>, int nMessage, bool bSuccess, const void*,
                                size_t) override
    {
        if (nMessage == m_nMessage)
            finish(bSuccess);
        else if (!bSuccess)
            m_nEarlyFailure = nMessage;
    }

    void OnDevToolsAgentDetached(CefRefPtr<CefBrowser>) override { finish(false); }

private:
    void finish(bool bSuccess)
    {
        // Dropping the registration can drop the last reference to this.
        CefRefPtr<ClearObserver> xKeep(this);
        std::function<void(bool)> fnDone = std::exchange(m_fnDone, nullptr);
        m_xRegistration = nullptr;
        if (fnDone)
            fnDone(bSuccess);
    }

    std::function<void(bool)> m_fnDone;
    CefRefPtr<CefRegistration> m_xRegistration;
    int m_nMessage = 0;
    int m_nEarlyFailure = 0;

    IMPLEMENT_REFCOUNTING(ClearObserver);
};
}

namespace officelabs
{
void clearBrowserStorage(const CefRefPtr<CefBrowser>& rBrowser, std::function<void(bool)> fnDone)
{
    CefRefPtr<ClearObserver> xObserver = new ClearObserver(std::move(fnDone));
    xObserver->start(rBrowser->GetHost());
}

} // namespace officelabs

#endif // HAVE_FEATURE_CEF

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
