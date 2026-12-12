#import <Foundation/Foundation.h>
#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>

extern "C"
{
    void* getViewFromWindow(NSWindow* window)
    {
        NSView* view = window.contentView;
        if (view.layer != nil) return view.layer;
        [view setWantsLayer: YES];

        CAMetalLayer* metalLayer = [CAMetalLayer layer];
        [view setLayer: metalLayer];
        return (void*)metalLayer;
    }
}
