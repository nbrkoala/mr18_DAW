#include "AtomicFile.h"

#include <cstdlib>
#include <iostream>

namespace
{
    void check (bool ok, const char* what)
    {
        if (! ok)
        {
            std::cerr << "FAIL: " << what << std::endl;
            std::exit (1);
        }
    }

    void write (const juce::File& f, const juce::String& contents)
    {
        if (f.existsAsFile()) f.deleteFile();
        check (f.replaceWithText (contents), "write test file");
    }

    juce::String read (const juce::File& f) { return f.loadFileAsString(); }
}

int main()
{
    const juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("mr18-atomic-file-tests");
    dir.deleteRecursively(); dir.createDirectory();

    // Replace existing file atomically; source consumed, backup unaffected.
    {
        const juce::File source = dir.getChildFile ("a.tmp");
        const juce::File dest = dir.getChildFile ("a.mr18");
        const juce::File backup = dir.getChildFile ("a.mr18.bak");
        write (source, "NEW"); write (dest, "ORIGINAL"); write (backup, "ORIGINAL");
        check (AtomicFile::renameReplace (source, dest), "rename replace success");
        check (read (dest) == "NEW", "dest replaced");
        check (! source.existsAsFile(), "source renamed");
        check (read (backup) == "ORIGINAL", "backup unaffected");
    }

    // Missing source rename failure: dest + backup intact, no copy/delete fallback.
    {
        const juce::File missing = dir.getChildFile ("missing.tmp");
        const juce::File dest = dir.getChildFile ("b.mr18");
        const juce::File backup = dir.getChildFile ("b.mr18.bak");
        write (dest, "ORIGINAL"); write (backup, "ORIGINAL");
        check (! AtomicFile::renameReplace (missing, dest), "rename failure result");
        check (read (dest) == "ORIGINAL", "rename failure leaves dest intact");
        check (read (backup) == "ORIGINAL", "rename failure leaves backup intact");
    }

    // Simulated rename-failure recovery: invalid/partial dest + valid backup.
    // Recover by rename `.restore`, never delete original first.
    {
        const juce::File dest = dir.getChildFile ("c.mr18");
        const juce::File backup = dir.getChildFile ("c.mr18.bak");
        const juce::File restore = dir.getChildFile ("c.mr18.restore");
        write (dest, "PARTIAL"); write (backup, "ORIGINAL");
        check (AtomicFile::restoreReplacing (backup, dest, ".restore"), "restore rename");
        check (read (dest) == "ORIGINAL", "restore recovered original");
        check (read (backup) == "ORIGINAL", "restore preserves backup");
        check (! restore.existsAsFile(), "restore tmp renamed");
    }

    // `.bak.prev` remains separate; restoring `.bak` doesn't overwrite it.
    {
        const juce::File dest = dir.getChildFile ("d.mr18");
        const juce::File backup = dir.getChildFile ("d.mr18.bak");
        const juce::File backupPrev = dir.getChildFile ("d.mr18.bak.prev");
        write (dest, "BAD"); write (backup, "CURRENT"); write (backupPrev, "PREVIOUS");
        check (AtomicFile::restoreReplacing (backup, dest, ".restore"), "restore with bak.prev");
        check (read (dest) == "CURRENT", "restore current backup");
        check (read (backupPrev) == "PREVIOUS", "backup.prev intact");
    }

    std::cout << "AtomicFileTests OK" << std::endl;
    return 0;
}
