#include "LicenseStorage.h"

juce::File LicenseStorage::getLicenseFile() const
{
    auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                 #if JUCE_MAC
                   .getChildFile ("Application Support")
                 #endif
                   .getChildFile ("Producersources")
                   .getChildFile (product);

    if (! dir.exists())
        dir.createDirectory();

    return dir.getChildFile ("license.dat");
}

juce::BlowFish LicenseStorage::makeCipher() const
{
    auto key = juce::SHA256 (juce::String (kObfuscationPass).toUTF8()).getRawData();
    return juce::BlowFish (key.getData(), (int) key.getSize());
}

bool LicenseStorage::save (const LicenseRecord& r) const
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("serialNumber",      r.serialNumber);
    obj->setProperty ("machineId",         r.machineId);
    obj->setProperty ("machineOs",         r.machineOs);
    obj->setProperty ("productSlug",       r.productSlug);
    obj->setProperty ("serverStatus",      r.serverStatus);
    obj->setProperty ("lastOnlineCheckMs", r.lastOnlineCheckMs);
    obj->setProperty ("offlineGraceEndMs", r.offlineGraceEndMs);

    const juce::String json = juce::JSON::toString (juce::var (obj));

    juce::MemoryBlock mb (json.toRawUTF8(), json.getNumBytesAsUTF8());
    makeCipher().encrypt (mb);

    return getLicenseFile().replaceWithData (mb.getData(), mb.getSize());
}

LicenseRecord LicenseStorage::load() const
{
    LicenseRecord r;

    auto file = getLicenseFile();
    if (! file.existsAsFile())
        return r;   // valid == false

    juce::MemoryBlock mb;
    if (! file.loadFileAsData (mb) || mb.getSize() == 0)
        return r;

    makeCipher().decrypt (mb);   // resizes mb in place (void return in JUCE 8)

    juce::String json = juce::String::fromUTF8 ((const char*) mb.getData(), (int) mb.getSize());
    // guard against any residual padding bytes after the JSON object
    json = json.fromFirstOccurrenceOf ("{", true, false)
               .upToLastOccurrenceOf ("}", true, false);

    juce::var parsed;
    if (juce::JSON::parse (json, parsed).failed() || ! parsed.isObject())
        return r;

    r.serialNumber      = parsed.getProperty ("serialNumber",      "").toString();
    r.machineId         = parsed.getProperty ("machineId",         "").toString();
    r.machineOs         = parsed.getProperty ("machineOs",         "").toString();
    r.productSlug       = parsed.getProperty ("productSlug",       "").toString();
    r.serverStatus      = parsed.getProperty ("serverStatus",      "").toString();
    r.lastOnlineCheckMs = (juce::int64) parsed.getProperty ("lastOnlineCheckMs", (juce::int64) 0);
    r.offlineGraceEndMs = (juce::int64) parsed.getProperty ("offlineGraceEndMs", (juce::int64) 0);
    r.valid             = r.serialNumber.isNotEmpty() && r.machineId.isNotEmpty();
    return r;
}

void LicenseStorage::erase() const
{
    getLicenseFile().deleteFile();
}
