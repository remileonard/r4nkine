// open_mac.mm - the menu File > Open of macOS and its dialog. A double click in the Finder comes from SDL, as a dropped file.
#include "app.h"

#import <Cocoa/Cocoa.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

@interface R4OpenMenu : NSObject
@property(nonatomic) r4fly::App *app;
- (void)open:(id)sender;
@end

@implementation R4OpenMenu

- (void)open:(id)sender {
    (void)sender;
    self.app->openRequest = true;
}

@end

namespace r4fly {

void installOpenMenu(App &app) {
    // the menu item does not keep its target
    static R4OpenMenu *target = nil;
    target = [[R4OpenMenu alloc] init];
    target.app = &app;
    NSMenu *file = [[NSMenu alloc] initWithTitle:@"File"];
    NSMenuItem *open = [file addItemWithTitle:@"Open…" action:@selector(open:) keyEquivalent:@"o"];
    open.target = target;
    NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:@"File" action:nil keyEquivalent:@""];
    item.submenu = file;
    NSMenu *bar = NSApp.mainMenu;
    // after the menu of the application, made by SDL
    [bar insertItem:item atIndex:MIN(1, bar.numberOfItems)];
}

std::vector<std::string> openDialog() {
    NSMutableArray<UTType *> *types = [NSMutableArray array];
    std::vector<std::string> extensions = assets::modelExtensions();
    extensions.push_back("path");
    for (const std::string &extension : extensions) {
        // several types can share an extension (.pfb, .bin)
        [types addObjectsFromArray:[UTType typesWithTag:@(extension.c_str()) tagClass:UTTagClassFilenameExtension conformingToType:nil]];
        UTType *type = [UTType typeWithFilenameExtension:@(extension.c_str())];
        if (type) {
            [types addObject:type];
        }
    }
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.allowsMultipleSelection = YES;
    panel.allowedContentTypes = types;
    std::vector<std::string> files;
    if ([panel runModal] == NSModalResponseOK) {
        for (NSURL *url in panel.URLs) {
            files.push_back(url.fileSystemRepresentation);
        }
    }
    return files;
}

} // namespace r4fly
