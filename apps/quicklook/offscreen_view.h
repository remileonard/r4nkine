// offscreen_view.h - a model drawn without a window: a CGL context, the standard viewer, and the pixels of the image.
#pragma once

#include "r4/assets/model.h"
#include "r4/gpu/device.h"
#include "r4/render/renderer.h"
#include "r4/render/viewer.h"

#include <OpenGL/OpenGL.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace r4quicklook {

class OffscreenView {
public:
    OffscreenView() = default;
    ~OffscreenView();
    OffscreenView(const OffscreenView &) = delete;
    OffscreenView &operator=(const OffscreenView &) = delete;

    bool open(std::string *error);
    // uploads the model and puts the view in front of it
    bool setModel(r4::assets::Model &model, std::string *error);
    // RGBA8, the rows from the top
    bool render(int width, int height, std::vector<uint8_t> &rgba);

    r4::render::Viewer &viewer() {
        return viewer_;
    }
    const char *deviceName() const {
        return device_->name();
    }

private:
    bool resize(int width, int height);
    void releaseTargets();

    CGLContextObj context_ = nullptr;
    std::unique_ptr<r4::gpu::Device> device_;
    std::unique_ptr<r4::render::Renderer> renderer_;
    r4::scene::NodePtr root_;
    r4::render::Viewer viewer_;
    // drawn with MSAA, then copied into the single sampled one, which can be read
    r4::gpu::RenderTargetHandle drawn_;
    r4::gpu::RenderTargetHandle resolved_;
    int width_ = 0;
    int height_ = 0;
    std::vector<uint8_t> rows_;
};

} // namespace r4quicklook
