#pragma once

#include <juce_core/juce_core.h>

// Keeps a secret (the user's AI API key) unreadable to other programs on disk.
// On Windows it uses DPAPI: only the same Windows user can decrypt the value.
// Elsewhere there is no OS store wired in, so the text is kept as-is.
namespace goa::secret
{
    // Text safe to write to a file. Starts with "dpapi:" when encrypted.
    juce::String protect (const juce::String& plain);

    // Reverse of protect(). Text that was never protected (an old ai.txt, or a
    // non-Windows build) is returned unchanged; a value that cannot be
    // decrypted (another user or machine) gives an empty string.
    juce::String unprotect (const juce::String& stored);
}
