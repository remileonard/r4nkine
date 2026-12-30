// preview.mm - the Quick Look preview of the models: the image of OffscreenView in a layer, the mouse on the standard viewer.
#import <Cocoa/Cocoa.h>
#import <Quartz/Quartz.h>
#import <os/log.h>

#include "offscreen_view.h"

namespace {

constexpr float kDegreesPerPoint = 0.25f;
constexpr float kDollyPerPoint = 0.05f;

os_log_t previewLog() {
    static os_log_t log = os_log_create("io.github.remileonard.r4fly", "preview");
    return log;
}

NSError *previewError(const std::string &text) {
    return [NSError errorWithDomain:@"r4quicklook" code:1 userInfo:@{NSLocalizedDescriptionKey : @(text.c_str())}];
}

} // namespace

@interface R4ModelView : NSView
- (BOOL)showModel:(r4::assets::Model &)model error:(std::string *)error;
- (NSString *)deviceName;
@end

@implementation R4ModelView {
    std::unique_ptr<r4quicklook::OffscreenView> _view;
    std::vector<uint8_t> _pixels;
}

- (instancetype)initWithFrame:(NSRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        self.wantsLayer = YES;
        self.layerContentsRedrawPolicy = NSViewLayerContentsRedrawDuringViewResize;
    }
    return self;
}

- (BOOL)showModel:(r4::assets::Model &)model error:(std::string *)error {
    _view = std::make_unique<r4quicklook::OffscreenView>();
    if (!_view->open(error) || !_view->setModel(model, error)) {
        _view.reset();
        return NO;
    }
    self.needsDisplay = YES;
    return YES;
}

- (NSString *)deviceName {
    return _view ? @(_view->deviceName()) : @"";
}

- (BOOL)wantsUpdateLayer {
    return YES;
}

- (void)updateLayer {
    const NSSize size = [self convertSizeToBacking:self.bounds.size];
    const int width = (int)size.width;
    const int height = (int)size.height;
    if (!_view || !_view->render(width, height, _pixels)) {
        return;
    }
    NSData *data = [NSData dataWithBytes:_pixels.data() length:_pixels.size()];
    CGDataProviderRef provider = CGDataProviderCreateWithCFData((__bridge CFDataRef)data);
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGImageRef image = CGImageCreate(width, height, 8, 32, (size_t)width * 4, space, (CGBitmapInfo)kCGImageAlphaNoneSkipLast, provider, nullptr, false, kCGRenderingIntentDefault);
    self.layer.contents = (__bridge id)image;
    CGImageRelease(image);
    CGColorSpaceRelease(space);
    CGDataProviderRelease(provider);
}

- (void)viewDidChangeBackingProperties {
    [super viewDidChangeBackingProperties];
    self.needsDisplay = YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event {
    return YES;
}

// else a drag moves the Quick Look panel
- (BOOL)mouseDownCanMoveWindow {
    return NO;
}

- (void)panBy:(NSEvent *)event {
    const float height = (float)MAX(self.bounds.size.height, 1);
    _view->viewer().pan((float)event.deltaX / height, (float)event.deltaY / height);
}

- (void)mouseDown:(NSEvent *)event {
    if (_view && event.clickCount == 2) {
        _view->viewer().home();
        self.needsDisplay = YES;
    }
}

- (void)mouseDragged:(NSEvent *)event {
    if (!_view) {
        return;
    }
    if (event.modifierFlags & NSEventModifierFlagShift) {
        [self panBy:event];
    } else {
        _view->viewer().rotate((float)event.deltaX * kDegreesPerPoint, (float)event.deltaY * kDegreesPerPoint);
    }
    self.needsDisplay = YES;
}

- (void)rightMouseDown:(NSEvent *)event {
}

- (void)rightMouseDragged:(NSEvent *)event {
    if (_view) {
        [self panBy:event];
        self.needsDisplay = YES;
    }
}

- (void)scrollWheel:(NSEvent *)event {
    if (_view) {
        const float steps = (float)event.scrollingDeltaY * (event.hasPreciseScrollingDeltas ? kDollyPerPoint : 1);
        _view->viewer().dolly(steps);
        self.needsDisplay = YES;
    }
}

- (void)magnifyWithEvent:(NSEvent *)event {
    if (_view) {
        _view->viewer().dolly((float)event.magnification * 5);
        self.needsDisplay = YES;
    }
}

@end

@interface R4PreviewController : NSViewController <QLPreviewingController>
@end

@implementation R4PreviewController {
    R4ModelView *_modelView;
    NSTextField *_status;
}

- (void)loadView {
    NSView *view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 900, 650)];
    _modelView = [[R4ModelView alloc] initWithFrame:view.bounds];
    _modelView.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [view addSubview:_modelView];
    _status = [NSTextField labelWithString:@""];
    _status.textColor = [NSColor colorWithWhite:1 alpha:0.7];
    _status.font = [NSFont systemFontOfSize:NSFont.smallSystemFontSize];
    _status.frame = NSMakeRect(10, 8, view.bounds.size.width - 20, 16);
    _status.autoresizingMask = NSViewWidthSizable | NSViewMaxYMargin;
    [view addSubview:_status];
    self.view = view;
    self.preferredContentSize = view.frame.size;
}

- (void)preparePreviewOfFileAtURL:(NSURL *)url completionHandler:(void (^)(NSError *))handler {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
      NSError *folderError = nil;
      const BOOL folderReadable = [NSFileManager.defaultManager contentsOfDirectoryAtPath:url.URLByDeletingLastPathComponent.path error:&folderError] != nil;
      std::string error;
      std::shared_ptr<r4::assets::Model> model = r4::assets::loadModel(url.fileSystemRepresentation, &error);
      dispatch_async(dispatch_get_main_queue(), ^{
        std::string failure = error;
        if (!model || ![self->_modelView showModel:*model error:&failure]) {
            os_log_error(previewLog(), "%{public}s", failure.c_str());
            handler(previewError(failure));
            return;
        }
        size_t triangles = 0;
        size_t lines = 0;
        for (const r4::assets::Mesh &mesh : model->meshes) {
            if (mesh.primitive == r4::assets::Primitive::TRIANGLES) {
                triangles += mesh.indices.size() / 3;
            } else if (mesh.primitive == r4::assets::Primitive::LINES) {
                lines += mesh.indices.size() / 2;
            }
        }
        NSString *access = folderReadable ? @"" : @" · folder not readable: textures and references are missing";
        self->_status.stringValue = [NSString stringWithFormat:@"%zu triangles · %zu lines · %zu images%@", triangles, lines, model->images.size(), access];
        os_log(previewLog(), "%{public}@, %{public}@, folder: %{public}@", self->_status.stringValue, self->_modelView.deviceName, folderReadable ? @"readable" : folderError.localizedDescription);
        handler(nil);
      });
    });
}

@end
