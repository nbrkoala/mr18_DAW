#pragma once

#include <juce_core/juce_core.h>

#if JUCE_WINDOWS
 #include <windows.h>
#else
 #include <cstdio>
#endif

namespace AtomicFile
{
    // Rename `source` onto `dest`, replacing an existing file atomically on the
    // same volume. Never falls back to copy/delete. Source + dest must be sibling
    // temp/final files for the strongest guarantee.
    inline bool renameReplace (const juce::File& source, const juce::File& dest)
    {
        if (source == dest)
            return source.existsAsFile();

        if (! source.existsAsFile())
            return false;

      #if JUCE_WINDOWS
        const auto src = source.getFullPathName().toWideCharPointer();
        const auto dst = dest.getFullPathName().toWideCharPointer();
        return MoveFileExW (src, dst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
      #else
        return std::rename (source.getFullPathName().toRawUTF8(),
                            dest.getFullPathName().toRawUTF8()) == 0;
      #endif
    }

    inline bool copyThenRenameReplace (const juce::File& source, const juce::File& dest)
    {
        if (! source.existsAsFile()) return false;

        const juce::File tmp = dest.getSiblingFile (dest.getFileName() + ".tmp");
        if (tmp.existsAsFile() && ! tmp.deleteFile()) return false;
        if (! source.copyFileTo (tmp)) { tmp.deleteFile(); return false; }

        const bool ok = renameReplace (tmp, dest);
        if (! ok && tmp.existsAsFile()) tmp.deleteFile();
        return ok;
    }

    inline bool restoreReplacing (const juce::File& backup, const juce::File& dest,
                                  const juce::String& restoreSuffix = ".restore")
    {
        if (! backup.existsAsFile()) return false;

        const juce::File restoreTmp = dest.getSiblingFile (dest.getFileName() + restoreSuffix);
        if (restoreTmp.existsAsFile() && ! restoreTmp.deleteFile()) return false;
        if (! backup.copyFileTo (restoreTmp)) { restoreTmp.deleteFile(); return false; }

        // POSIX rename replacement keeps dest intact if rename fails; Windows
        // MoveFileEx receives no copy fallback. Do NOT delete dest first.
        const bool ok = renameReplace (restoreTmp, dest);
        if (restoreTmp.existsAsFile()) restoreTmp.deleteFile();   // no-op after rename
        return ok;
    }
}
