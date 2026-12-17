#import <AppKit/AppKit.h>
#include "MacStatusItem.h"

// Projeto compila .mm sem ARC por padrão; o guard mantém o arquivo válido
// caso o flag mude no futuro.
#if __has_feature(objc_arc)
    #define MR18_ARC 1
#else
    #define MR18_ARC 0
#endif

namespace MacStatusItem
{
    static NSStatusItem* statusItem = nil;

    static void removeItem()
    {
        if (statusItem == nil)
            return;

        [[NSStatusBar systemStatusBar] removeStatusItem: statusItem];
       #if !MR18_ARC
        [statusItem release];
       #endif
        statusItem = nil;
    }

    void setText (const juce::String& text)
    {
        if (text.isEmpty())
        {
            removeItem();
            return;
        }

        if (statusItem == nil)
        {
            statusItem = [[NSStatusBar systemStatusBar] statusItemWithLength: NSVariableStatusItemLength];
           #if !MR18_ARC
            [statusItem retain];
           #endif
        }

        if (statusItem == nil)
            return;

        NSString* s = [NSString stringWithUTF8String: text.toRawUTF8()];

        if (s == nil)
            return;

        // Dígitos tabulares: o número não "pula" de largura a cada amostra.
        NSFont* font = [NSFont monospacedDigitSystemFontOfSize: [NSFont smallSystemFontSize]
                                                       weight: NSFontWeightRegular];
        NSAttributedString* title = [[NSAttributedString alloc] initWithString: s
                                                                   attributes: @{ NSFontAttributeName: font }];
        NSStatusBarButton* button = [statusItem button];
        [button setAttributedTitle: title];
        [button setToolTip: @"MR18 DAW"];
       #if !MR18_ARC
        [title release];
       #endif
    }

    void remove()
    {
        removeItem();
    }
}
