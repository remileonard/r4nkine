// ui_panel - r4::ui over a scene: a panel drives the spin, color and style of a box; a second panel shows the other
// widgets: number field, list, table, modal panel and a canvas with a map that the mouse moves and zooms.
#include "common/example.h"
#include "common/shapes.h"

#include "r4/render/renderer.h"
#include "r4/scene/node.h"
#include "r4/ui/ui.h"

using namespace r4;

int main(int argc, char **argv) {
    example::Window win;
    if (!win.open("ui_panel", argc, argv)) {
        return 1;
    }
    render::Renderer renderer(*win.device);
    renderer.environment().lightDirection = normalize(Vec3{0.4f, 0.7f, -0.6f});

    auto root = scene::make<scene::Group>();
    auto spinner = scene::make<scene::Group>();
    root->addChild(spinner);
    assets::Material material;
    material.specular = {0.3f, 0.3f, 0.3f};
    auto geode = scene::make<scene::Geode>();
    auto mesh = renderer.uploadMesh(example::box({2, 2, 2}));
    spinner->addChild(geode);

    bool spin = true;
    bool lighting = true;
    float speed = 45;
    float angle = 0;
    float fov = 45;
    Vec3 color{0.9f, 0.55f, 0.2f};
    Vec3 last{-1, -1, -1};
    int style = 0;
    bool openColor = true;
    int count = 3;
    int picked = 0;
    int row = -1;
    int marker = -1;
    float panX = 0;
    float panY = 0;
    float zoom = 1;
    const std::vector<std::string> names = {"Alpha", "Bravo", "Charlie", "Delta"};
    const float markers[4][2] = {{-60, -30}, {40, -50}, {70, 40}, {-30, 55}};

    win.distance = 7;
    render::Camera camera;
    while (win.poll()) {
        ui::Context &gui = win.beginGui();
        const float barH = 22;
        gui.beginMenuBar({0, 0, (float)win.pointWidth, barH});
        if (gui.beginMenu("File")) {
            if (gui.beginMenu("Style")) {
                if (gui.menuItem("Filled", style == 0)) {
                    style = 0;
                }
                if (gui.menuItem("Lines", style == 1)) {
                    style = 1;
                }
                gui.endMenu();
            }
            gui.menuSeparator();
            if (gui.menuItem("Reset")) {
                angle = 0;
            }
            gui.endMenu();
        }
        if (gui.beginMenu("View")) {
            gui.menuCheck("Spin", spin);
            gui.menuCheck("Lighting", lighting);
            gui.endMenu();
        }
        gui.endMenuBar();
        gui.beginPanel("box", {0, barH, 260, (float)win.pointHeight - barH}, "ui_panel");
        gui.message("Drag in the view to turn.");
        gui.columns(2);
        gui.toggle("Spin", spin);
        if (gui.button("Reset")) {
            angle = 0;
        }
        gui.columns(1);
        gui.slider("Speed", speed, 0, 360, "%.0f deg/s");
        gui.slider("Field of View", fov, 20, 90, "%.0f");
        gui.menu("Style", style, {"Filled", "Lines"});
        gui.toggle("Lighting", lighting);
        if (gui.section("Color", openColor)) {
            gui.color("Box", color);
        }
        win.cameraControls(30);
        gui.endPanel();

        const float right = (float)win.pointWidth - 300;
        gui.beginPanel("widgets", {right, barH, 300, (float)win.pointHeight - barH}, "Widgets");
        gui.inputInt("Count", count);
        gui.separator();
        gui.label("A label in red", ui::Color::rgb(0.8f, 0.1f, 0.1f));
        for (int i = 0; i < (int)names.size(); i++) {
            if (gui.selectable(names[i].c_str(), picked == i)) {
                picked = i;
            }
        }
        gui.beginTable("objects", {"Name", "X", "Y"}, {2, 1, 1});
        for (int i = 0; i < 4; i++) {
            ui::Color mark = i == marker ? ui::Color::rgb(0.4f, 0.2f, 0.1f) : ui::Color{0, 0, 0, 0};
            if (gui.tableRow({names[i], std::to_string((int)markers[i][0]), std::to_string((int)markers[i][1])}, row == i, mark)) {
                row = i;
            }
        }
        gui.endTable();
        if (gui.button("Open the modal panel")) {
            gui.openModal("about");
        }
        ui::Rect map = gui.next(220);
        gui.beginCanvas("map", map);
        gui.fill(map, ui::Color::rgb(0.1f, 0.15f, 0.1f));
        const float cx = map.x + map.w * 0.5f + panX;
        const float cy = map.y + map.h * 0.5f + panY;
        for (int k = -4; k <= 4; k++) {
            gui.line(cx + k * 25 * zoom, map.y, cx + k * 25 * zoom, map.y + map.h, ui::Color::rgb(0.25f, 0.3f, 0.25f));
            gui.line(map.x, cy + k * 25 * zoom, map.x + map.w, cy + k * 25 * zoom, ui::Color::rgb(0.25f, 0.3f, 0.25f));
        }
        gui.triangle(cx - 30 * zoom, cy + 10 * zoom, cx + 30 * zoom, cy + 10 * zoom, cx, cy - 20 * zoom, ui::Color{0, 255, 0, 100});
        gui.circle(cx, cy, 50 * zoom, ui::Color::rgb(1, 0.6f, 0.2f));
        gui.fillCircle(cx, cy, 2, ui::Color::rgb(1, 0.6f, 0.2f));
        for (int i = 0; i < 4; i++) {
            ui::Rect m{cx + markers[i][0] * zoom - 4, cy + markers[i][1] * zoom - 4, 8, 8};
            gui.rect(m, i == marker ? ui::Color::rgb(1, 1, 0) : ui::Color::rgb(0, 1, 1));
            gui.text(m.x + m.w + 2, m.y - 2, names[i].c_str(), ui::Color::rgb(1, 1, 1));
            if (gui.clickable(&markers[i], m)) {
                marker = i;
            }
        }
        float dx = 0;
        float dy = 0;
        if (gui.drag("map", map, dx, dy)) {
            panX += dx;
            panY += dy;
        }
        const float notches = gui.wheel(map);
        if (notches != 0) {
            zoom = std::max(0.25f, std::min(4.0f, zoom * (notches > 0 ? 1.1f : 1 / 1.1f)));
        }
        gui.endCanvas();
        gui.label("Drag the map to move it, turn the wheel to zoom.");
        gui.endPanel();

        if (gui.beginModal("about", "Modal panel", 260, 120)) {
            gui.message("Only this panel takes the mouse.");
            if (gui.button("Close")) {
                gui.closeModal();
            }
            gui.endModal();
        }
        win.endGui();

        if (spin) {
            angle += speed / 60.0f;
        }
        spinner->setMatrix(rotate(radians(angle), {0, 0, 1}));
        if (color != last) {
            material.diffuse = {color, 1};
            geode->clearDrawables();
            geode->addDrawable({mesh, renderer.createMaterial(material)});
            last = color;
        }
        renderer.setWireframe(style == 1);
        renderer.options().lighting = lighting;

        win.apply(camera, 0.1f, 100);
        camera.perspective(fov, win.height > 0 ? (float)win.width / win.height : 1, 0.1f, 100);
        renderer.render(*root, camera, 0, 0, win.width, win.height);
        win.drawGui();
        win.swap();
    }
    return 0;
}
