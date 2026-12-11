#import <Foundation/Foundation.h>
#include <string>

std::string resolveMacAliasPath (const char* utf8Path);

// Resolve atalhos (aliases) do Finder no macOS. Retorna vazio quando o
// arquivo não é um alias ou quando o destino não pôde ser encontrado.
std::string resolveMacAliasPath (const char* utf8Path)
{
    @autoreleasepool
    {
        if (utf8Path == nullptr)
            return {};

        NSString* p = [NSString stringWithUTF8String:utf8Path];

        if (p == nil)
            return {};

        NSURL* url = [NSURL fileURLWithPath:p];
        NSError* err = nil;
        NSURL* resolved = [NSURL URLByResolvingAliasFileAtURL:url
                                                      options:NSURLBookmarkResolutionWithoutUI
                                                        error:&err];

        if (resolved != nil)
        {
            NSString* rp = [resolved path];

            if (rp != nil && ![rp isEqualToString:p])
                return std::string ([rp UTF8String]);
        }
    }

    return {};
}
