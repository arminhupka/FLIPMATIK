#pragma once

#include <juce_core/juce_core.h>
#include <juce_cryptography/juce_cryptography.h>

/*  Per-product local license record, persisted as a lightly-encrypted JSON
    blob in the user's application-data folder.  Nothing here ever goes into
    the plugin's APVTS state / presets.

    File location:
      macOS   : ~/Library/Application Support/Producersources/<ProductName>/license.dat
      Windows : %APPDATA%/Producersources/<ProductName>/license.dat                      */
struct LicenseRecord
{
    juce::String serialNumber;
    juce::String machineId;
    juce::String machineOs;
    juce::String productSlug;
    juce::String serverStatus;

    juce::int64 lastOnlineCheckMs = 0;   // ms since epoch of last successful online check
    juce::int64 offlineGraceEndMs = 0;   // 0 == not currently in an offline-grace window

    bool valid = false;                  // false if no/!corrupt file
};

class LicenseStorage
{
public:
    explicit LicenseStorage (juce::String productName) : product (std::move (productName)) {}

    juce::File getLicenseFile() const;

    bool          save (const LicenseRecord& record) const;
    LicenseRecord load() const;
    void          erase() const;

private:
    juce::BlowFish makeCipher() const;

    juce::String product;

    // NOTE: lightweight obfuscation only. Anything shipped in the binary is
    // ultimately extractable — see the security TODOs in LicenseManager.h.
    static constexpr const char* kObfuscationPass = "PITCHFIEND-PS-LICENSE-v1";

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LicenseStorage)
};
