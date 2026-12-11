#include "SecretStore.h"

#if JUCE_WINDOWS
 #include <windows.h>
 #include <wincrypt.h>
 #pragma comment (lib, "Crypt32.lib")
#endif

namespace goa::secret
{
static const juce::String prefix ("dpapi:");

#if JUCE_WINDOWS
static juce::String transform (const void* data, size_t size, bool encrypt)
{
    DATA_BLOB in { (DWORD) size, (BYTE*) data }, out {};
    const BOOL ok = encrypt ? CryptProtectData   (&in, L"GoaSynth", nullptr, nullptr, nullptr, 0, &out)
                            : CryptUnprotectData (&in, nullptr,     nullptr, nullptr, nullptr, 0, &out);
    if (! ok)
        return {};

    const juce::MemoryBlock result (out.pbData, out.cbData);
    LocalFree (out.pbData);
    return encrypt ? juce::Base64::toBase64 (result.getData(), result.getSize())
                   : juce::String::fromUTF8 ((const char*) result.getData(), (int) result.getSize());
}
#endif

juce::String protect (const juce::String& plain)
{
   #if JUCE_WINDOWS
    if (plain.isEmpty())
        return {};
    const auto enc = transform (plain.toRawUTF8(), plain.getNumBytesAsUTF8(), true);
    return enc.isEmpty() ? plain : prefix + enc;
   #else
    return plain;
   #endif
}

juce::String unprotect (const juce::String& stored)
{
    if (! stored.startsWith (prefix))
        return stored;

   #if JUCE_WINDOWS
    juce::MemoryOutputStream raw;
    if (! juce::Base64::convertFromBase64 (raw, stored.substring (prefix.length())))
        return {};
    return transform (raw.getData(), raw.getDataSize(), false);
   #else
    return {};
   #endif
}
}
