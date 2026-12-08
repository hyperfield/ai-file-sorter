#include "MacMetalProbe.hpp"
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

bool has_usable_metal_device()
{
#if defined(__x86_64__)
    // Match the full build's CPU-only Intel policy until usable memory and
    // inference have been validated on supported native Intel hardware.
    return false;
#else
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (!device) return false;
        id<MTLCommandQueue> queue = [device newCommandQueue];
        const bool usable = queue != nil && device.recommendedMaxWorkingSetSize > 0;
#if !__has_feature(objc_arc)
        [queue release];
        [device release];
#endif
        return usable;
    }
#endif
}
