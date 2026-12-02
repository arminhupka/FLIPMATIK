#pragma once

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include "LicenseConfig.h"
#include "LicenseApiClient.h"
#include "LicenseStorage.h"

/*  Owns all license state and orchestrates activation / revalidation.

    Threading model:
      - All state mutation happens on the MESSAGE thread.
      - Network calls run on a short-lived background thread (Thread::launch);
        results are marshalled back with MessageManager::callAsync, guarded by
        a WeakReference so a destroyed manager is never touched.
      - The audio thread only ever reads `isUnlocked()` (a std::atomic<bool>).

    SECURITY TODOs (kept compatible with the current server for now):
      * Replace the GET activation with POST /api/auth/juce + JSON body.
      * Stop shipping a shared product secret; move to challenge/response or a
        server-signed activation token, and store only that signed token here.
      * Have the server issue an expiry / "last verified" timestamp we honour.
      * Add rate limiting + an authenticated reset portal on the backend.
      * Add product slug/version to the request; add a deactivation endpoint.       */
class LicenseManager : public juce::ChangeBroadcaster
{
public:
    enum class State { Checking, Unlocked, Locked, OfflineGrace, Expired };

    LicenseManager();
    ~LicenseManager() override = default;

    // ---- audio-thread safe ----
    bool isUnlocked() const noexcept { return unlockedFlag.load(); }
    bool isChecking() const noexcept { return checkingFlag.load(); }

    // ---- message-thread reads (UI) ----
    State        getState() const noexcept        { return state.load(); }
    int          getOfflineDaysLeft() const noexcept { return offlineDaysLeft.load(); }
    juce::String getStatusMessage() const;
    bool         hasStoredLicense() const;
    juce::String getMachineId() const             { return machineId; }
    juce::URL    getManagementUrl() const { return juce::URL (licenseconfig::kAccountUrl); }

    // ---- actions (call on the message thread) ----
    void checkOnStartup();
    void activate (juce::String serialNumber);
    void logout();
    void refreshOnline();

private:
    void setStatus (const juce::String&);
    void runRequest (LicenseApiClient::Request req, bool isActivation);
    void applyActivation   (const ActivationResult&, const LicenseApiClient::Request&);
    void applyRevalidation (const ActivationResult&);
    void enterOfflineGrace();

    LicenseApiClient::Request makeRequest (const juce::String& serial) const;
    static juce::String computeMachineId();
    static juce::String currentOs();

    std::atomic<bool>  unlockedFlag { false };
    std::atomic<bool>  checkingFlag { false };
    std::atomic<State> state { State::Checking };
    std::atomic<int>   offlineDaysLeft { 0 };

    juce::String statusMessage;
    juce::CriticalSection statusLock;

    juce::String machineId, machineOs, productSlug, secret, productName, productVersion;
    LicenseStorage storage { licenseconfig::kProductName };

    static constexpr int kGraceDays = 10;

    JUCE_DECLARE_WEAK_REFERENCEABLE (LicenseManager)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LicenseManager)
};
