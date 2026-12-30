// host.mm - the application that carries the Quick Look extension: macOS finds the extension when the application is opened once.
#import <Cocoa/Cocoa.h>

int main() {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSAlert *alert = [[NSAlert alloc] init];
        alert.messageText = @"R4nkine Quick Look";
        alert.informativeText = @"The preview of the OpenFlight models (.flt) is installed. Select a model in the Finder and press the space bar.\n\nIf there is no preview, enable the extension in System Settings, in the Quick Look extensions.";
        [NSApp activateIgnoringOtherApps:YES];
        [alert runModal];
    }
    return 0;
}
