#include "offscreen_view.h"

#include <dlfcn.h>

#include <algorithm>
#include <cstring>

namespace r4quicklook {

namespace {

void *glFunction(const char *name) {
    static void *library = dlopen("/System/Library/Frameworks/OpenGL.framework/OpenGL", RTLD_LAZY | RTLD_LOCAL);
    return library ? dlsym(library, name) : nullptr;
}

} // namespace

OffscreenView::~OffscreenView() {
    if (!context_) {
        return;
    }
    CGLSetCurrentContext(context_);
    if (device_) {
        releaseTargets();
    }
    root_.reset();
    renderer_.reset();
    device_.reset();
    CGLSetCurrentContext(nullptr);
    CGLReleaseContext(context_);
}

bool OffscreenView::open(std::string *error) {
    const CGLPixelFormatAttribute attributes[] = {kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_GL4_Core, kCGLPFAAllowOfflineRenderers, (CGLPixelFormatAttribute)0};
    CGLPixelFormatObj format = nullptr;
    GLint count = 0;
    CGLError status = CGLChoosePixelFormat(attributes, &format, &count);
    if (status == kCGLNoError && !format) {
        status = kCGLBadPixelFormat;
    }
    if (status == kCGLNoError) {
        status = CGLCreateContext(format, nullptr, &context_);
        CGLReleasePixelFormat(format);
    }
    if (status != kCGLNoError) {
        *error = std::string("no OpenGL context: ") + CGLErrorString(status);
        return false;
    }
    CGLSetCurrentContext(context_);
    device_ = r4::gpu::createGLDevice(glFunction, error);
    if (!device_) {
        return false;
    }
    device_->setHostInterop(false);
    renderer_ = std::make_unique<r4::render::Renderer>(*device_);
    if (!renderer_->error().empty()) {
        *error = renderer_->error();
        return false;
    }
    renderer_->options().anisotropy = 8;
    return true;
}

bool OffscreenView::setModel(r4::assets::Model &model, std::string *error) {
    CGLSetCurrentContext(context_);
    r4::assets::markSky(model);
    root_ = renderer_->upload(model);
    const r4::Sphere bounds = root_->bounds();
    if (bounds.empty()) {
        *error = "the model has no geometry";
        return false;
    }
    viewer_.fov = 45;
    viewer_.world = root_.get();
    viewer_.frame(bounds);
    return true;
}

void OffscreenView::releaseTargets() {
    if (drawn_) {
        device_->destroyRenderTarget(drawn_);
    }
    if (resolved_) {
        device_->destroyRenderTarget(resolved_);
    }
    drawn_ = {};
    resolved_ = {};
}

bool OffscreenView::resize(int width, int height) {
    if (drawn_ && resolved_ && width == width_ && height == height_) {
        return true;
    }
    releaseTargets();
    r4::gpu::RenderTargetDesc desc;
    desc.width = width;
    desc.height = height;
    desc.samples = 4;
    drawn_ = device_->createRenderTarget(desc);
    desc.samples = 1;
    desc.depth = false;
    resolved_ = device_->createRenderTarget(desc);
    width_ = width;
    height_ = height;
    return drawn_ && resolved_;
}

bool OffscreenView::render(int width, int height, std::vector<uint8_t> &rgba) {
    if (!root_ || width <= 0 || height <= 0) {
        return false;
    }
    CGLSetCurrentContext(context_);
    if (!resize(width, height)) {
        return false;
    }
    r4::render::Camera camera;
    viewer_.apply(camera, (float)width / (float)height);
    renderer_->setTarget(drawn_);
    renderer_->render(*root_, camera, 0, 0, width, height);
    device_->copyRenderTarget(drawn_, resolved_);

    const size_t stride = (size_t)width * 4;
    rows_.resize(stride * height);
    rgba.resize(stride * height);
    r4::gpu::ClearValues keep;
    keep.color = false;
    keep.depth = false;
    device_->beginPass(resolved_, 0, 0, width, height, keep);
    const bool read = device_->readPixels(0, 0, width, height, rows_.data());
    device_->endPass();
    for (int y = 0; y < height; y++) {
        std::memcpy(&rgba[stride * y], &rows_[stride * (height - 1 - y)], stride);
    }
    return read;
}

} // namespace r4quicklook
