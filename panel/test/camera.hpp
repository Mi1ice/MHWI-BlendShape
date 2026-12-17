// Included by preview.cpp. Use local memory for the build-specific slots and objects.
#include "../PreviewCamera.hpp"
#include "../PanelLayout.hpp"

namespace camera_test {
namespace cam = morphgui::camera;
using cam::Address;

void check() {
    using namespace std::chrono_literals;
    auto* image = static_cast<unsigned char*>(VirtualAlloc(nullptr, 0x51c5000,
        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    assert(image);
    const auto game = reinterpret_cast<Address>(image);
    const auto area = game + 0x1000, top = game + 0xa000, system = game + 0xb000;
    const auto camera = game + 0xc000, actor = game + 0xd000;
    auto word = [](Address at) -> Address& { return *reinterpret_cast<Address*>(at); };
    word(game + 0x51c42b8) = area;
    word(area) = game + 0x33f8078;
    *reinterpret_cast<unsigned*>(area + 0x803c) = 1;
    word(area + 0x8048) = top;
    word(top) = game + 0x1234;
    word(game + 0x51c4400) = system;
    word(system) = game + 0x33f82a8;
    word(system + 0x50) = game + 0x350d160;
    word(system + 0x58) = camera;
    word(system + 0x70) = 1;
    word(camera) = game + cam::table;
    auto* lens = reinterpret_cast<float*>(camera + 0x140);
    lens[0] = 16.f/9;
    lens[1] = 53;
    word(actor) = game + 0x34a6d18;
    *reinterpret_cast<unsigned char*>(actor + 12) = 2;
    const float feet[]{1791.402f,2931.979f,-613.9661f};
    std::memcpy(reinterpret_cast<void*>(actor + 0x160), feet, sizeof feet);
    std::memcpy(image + cam::call, cam::callBytes, sizeof cam::callBytes);
    std::memcpy(image + cam::native, cam::entryBytes, sizeof cam::entryBytes);
    const auto original = game + cam::native, hook = game + 0x11000;
    auto& slot = word(game + cam::table + 34 * sizeof(Address));
    slot = original;
    cam::Preview preview{game, reinterpret_cast<cam::ViewFn>(hook)};
    const auto scene = cam::scene(game);
    assert(scene.camera == camera && scene.top == top);
    MHWI_CharacterSnapshot live{1,actor};
    const std::array<float,16> native{.789541f,.1823833f,.5859704f,0, 0,.9548192f,-.2971875f,0,
        -.6136978f,.2346417f,.7538689f,0, -1796,-3154.037f,-172.0172f,1};
    const auto caller = game + cam::call + 6;
    auto now = cam::Clock::now();
    preview.visibility(true, now);
    preview.panelFraction = 0; // Check the unshifted basis first.
    auto sample = [&](std::chrono::milliseconds step) {
        now += step;
        preview.publish(scene, &live, now);
        auto view = native;
        preview.apply(caller, camera, view.data(), now);
        return view;
    };
    auto unchanged = [&](Address site) {
        auto view = native;
        preview.apply(site, camera, view.data(), now);
        assert(view == native);
    };
    for (int i = 0; i < 3; ++i) {
        preview.maintain(true);
        assert(slot == hook);
        unchanged(caller);
        assert(sample(0ms) == native);
        const auto view = sample(250ms);
        for (int k = 0; k < 12; ++k) assert(std::abs(view[k]-native[k]) < .00001f);
        assert(view[15] == 1);
        for (int k = 0; k < 3; ++k) {
            const auto value = feet[0]*view[k] + (feet[1]+90)*view[k+4] + feet[2]*view[k+8] + view[k+12];
            assert(std::abs(value + (k == 2 ? 260.f : 0.f)) < .01f);
        }
        preview.publish();
        unchanged(caller);
        preview.maintain(false);
        assert(slot == original);
    }
    preview.maintain(true);
    preview.publish(scene, &live, now - morphgui::visibility::lifetime);
    unchanged(caller);
    preview.publish(scene, &live, now);
    unchanged(caller + 1);
    auto withRotation = [&](std::array<float,4> q) {
        auto rotation = reinterpret_cast<void*>(actor + 0x170);
        std::memcpy(rotation, q.data(), sizeof q);
        sample(0ms);
        auto view = sample(650ms);
        assert(!std::memcmp(rotation, q.data(), sizeof q));
        return view;
    };
    const auto fallback = withRotation({});
    assert(fallback != native);
    assert(withRotation({0,0,0,2}) == fallback);
    assert(withRotation({0,NAN,0,1}) == fallback);
    assert(withRotation({.70710678f,0,0,.70710678f}) == fallback);
    auto front = [&](float y, float w, float fx, float fz) {
        const auto v = withRotation({0,y,0,w});
        const std::array<float,12> basis{fz,0,fx,0, 0,1,0,0, -fx,0,fz,0};
        for (size_t i = 0; i < basis.size(); ++i) assert(std::abs(v[i]-basis[i]) < .00001f);
        assert(v[15] == 1);
        const float eye[]{feet[0]+260*fx, feet[1]+90, feet[2]+260*fz};
        for (int k = 0; k < 3; ++k)
            assert(std::abs(eye[0]*v[k] + eye[1]*v[k+4] + eye[2]*v[k+8] + v[k+12]) < .01f);
    };
    front(0,1,0,1);
    front(1,0,0,-1);
    front(.70710678f,.70710678f,1,0);
    front(-.70710678f,.70710678f,-1,0);
    front(-.7990074f,-.6013212f,.9609202f,-.2768256f);

    // Head 004 has 821 keys on each of four meshes. The worker publishes the
    // snapshot taken before selection, so one long tick can restart the camera.
    panel::Preview head;
    static unsigned calls;
    head.api.mesh = [](uint64_t, unsigned, unsigned* count) { *count = 821; return 1; };
    head.api.name = [](uint64_t h, unsigned, unsigned key, char* out, unsigned capacity) {
        ++calls;
        const auto name = std::to_string(h) + "-" + std::to_string(key);
        const auto size = static_cast<unsigned>(name.size() + 1);
        if (capacity >= size) std::memcpy(out, name.c_str(), size);
        return size;
    };
    MHWI_EquipmentInfo info{};
    info.generation = 1;
    info.mesh_count = 4;
    const auto steady = sample(250ms);
    unsigned ticks = 0;
    do {
        const auto checked = now;
        calls = 0;
        head.select(info, panel::allMeshes);
        now += calls * 25us;
        preview.publish(scene, &live, checked);
        auto view = native;
        preview.apply(caller, camera, view.data(), now);
        assert(view == steady && preview.motion.active);
        now += 7ms;
        assert(++ticks < 100);
    } while (!head.handle);
    assert(head.keys.size() == 821 && head.keys.back().members.size() == 4);
    assert(!head.select(info, 2) && !head.handle);
    assert(!head.select(info, 1) && !head.handle && head.keys.front().members.front().mesh == 1);
    ++info.generation;
    while (!head.select(info, 1)) assert(!head.handle && ++ticks < 120);
    assert(head.keys.size() == 821 && head.keys.front().name == "2-0");
    assert(head.keys.back().members.size() == 1 && head.keys.back().members.front().mesh == 1);
    now = preview.until;
    unchanged(caller);
    assert(!preview.motion.active && sample(0ms) == native && sample(250ms) == steady);
    std::puts("PASS head selection preserves the camera and drops unfinished keys on selection change");

    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {900,800};
    unsigned char* pixels{};
    int width{}, height{};
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    float slider{}, scroll{};
    morphgui::PanelLayout layout;
    bool opened = true;
    auto panel = [&](float x, float y, bool down) {
        io.AddMousePosEvent(x,y);
        io.AddMouseButtonEvent(0,down);
        ImGui::NewFrame();
        assert(layout.begin(opened));
        const auto rect = ImGui::GetCurrentWindow()->Rect();
        assert(rect.Min.x == 0 && rect.Min.y == 0 && rect.Max.y == io.DisplaySize.y);
        preview.controls(now);
        ImGui::End();
        ImGui::Render();
        return rect.Max.x;
    };
    assert(panel(100,10,false) == 300);
    panel(100,10,true);
    panel(200,200,true);
    assert(panel(200,200,false) == 300);
    panel(297,400,false);
    panel(297,400,true);
    panel(447,400,true);
    assert(panel(447,400,false) == 450);
    io.DisplaySize = {1600,900};
    assert(panel(600,400,false) == 800);
    io.DisplaySize = {900,800};
    std::puts("PASS camera panel fixed left, full height, right edge only and proportional resize");

    auto centered = [&](const auto& view, float heightAboveFeet, float distance, float fraction) {
        float xyz[3];
        for (int i = 0; i < 3; ++i)
            xyz[i] = feet[0]*view[i] + (feet[1]+heightAboveFeet)*view[i+4] + feet[2]*view[i+8] + view[i+12];
        const float ndc = xyz[0] / (-xyz[2] * lens[0] * std::tan(lens[1]*cam::pi/360.f));
        assert(std::abs(ndc-fraction) < .0001f && std::abs(xyz[1]) < .01f);
        assert(std::abs(std::hypot(xyz[0],xyz[2])-distance) < .01f);
    };
    centered(withRotation({0,0,0,1}),90,260,.5f);
    auto mouse = [&](float x, float y, int button = -1, bool down = false, float wheel = 0) {
        withRotation({0,0,0,1});
        io.AddMousePosEvent(x,y);
        if (button >= 0) io.AddMouseButtonEvent(button, down);
        if (wheel) io.AddMouseWheelEvent(0,wheel);
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0,0});
        ImGui::SetNextWindowSize({300,300});
        ImGui::Begin("camera");
        ImGui::SetCursorScreenPos({20,80});
        ImGui::SliderFloat("weight", &slider, 0, 1);
        ImGui::Dummy({1,800});
        scroll = ImGui::GetScrollY();
        preview.controls(now);
        ImGui::End();
        ImGui::Render();
        return sample(650ms);
    };
    mouse(100,90); // Allow ImGui to initialize focus before the first slider click.
    const auto initial = mouse(100,90);
    centered(initial,90,260,1.f/3);
    const auto tools = ImGui::FindWindowByName("##camera-tools")->Rect();
    assert(tools.Min.x > 450 && tools.Max.x == 888 && tools.Min.y == 12);
    const ImVec2 click{tools.GetCenter().x, tools.Min.y + ImGui::GetFrameHeight()/2};
    const ImVec2 hint{click.x, tools.Max.y - ImGui::GetFrameHeight()/2};
    auto tooltip = [] {
        for (const auto* window : ImGui::GetCurrentContext()->Windows)
            if (window->Active && (window->Flags & ImGuiWindowFlags_Tooltip)) return true;
        return false;
    };
    mouse(click.x,click.y);
    assert(mouse(click.x,click.y,-1,false,1) == initial && !tooltip());
    mouse(hint.x,hint.y);
    assert(mouse(hint.x,hint.y,-1,false,1) == initial && tooltip());
    mouse(hint.x,hint.y,0,true);
    assert(preview.drag == -1);
    mouse(hint.x,hint.y,0,false);
    mouse(100,90);
    assert(!tooltip());
    std::puts("PASS camera hover-only help and both floating buttons block zoom and drag");
    mouse(100,90,0,true);
    assert(mouse(500,400) == initial && slider == 1.f);
    mouse(500,400,0,false);
    mouse(100,100);
    assert(mouse(100,100,-1,false,-1) == initial && scroll > 0);
    mouse(500,400,0,true);
    const auto side = mouse(680,400);
    centered(side,90,260,1.f/3);
    assert(std::abs(preview.motion.current.yaw+cam::pi/2) < .00001f);
    for (float y : {10.f,790.f}) {
        const auto pole = mouse(680,y);
        const float sign = y < 400 ? -1.f : 1.f;
        centered(pole,90,260,1.f/3);
        assert(std::abs(pole[1]-sign) < .00001f && pole[6]*sign > .9f);
    }
    const auto released = mouse(680,790,0,false);
    assert(mouse(600,400) == released);
    mouse(600,400,0,true);
    assert(mouse(100,100) == released && mouse(600,500) == released);
    mouse(600,500,0,false);
    preview.publish(); // Close and reopen without waiting for worker uninstallation.
    assert(mouse(600,500) == initial);
    mouse(600,500,2,true);
    const auto raised = mouse(600,200);
    assert(std::abs(raised[13]-initial[13]+78) < .01f && raised[14] == initial[14]);
    mouse(600,200,2,false);
    assert(mouse(600,300) == raised);
    mouse(600,200);
    const auto nearView = mouse(600,200,-1,false,50);
    centered(nearView,168,20,1.f/3);
    const auto farView = mouse(600,200,-1,false,-50);
    centered(farView,168,600,1.f/3);
    word(area + 0x8048) = top + 8;
    assert(mouse(600,200,-1,false,3) == native);
    word(area + 0x8048) = top;
    assert(mouse(600,200) == farView);
    std::puts("PASS camera orbit, poles, pan, zoom bounds, UI isolation, release and reopen");

    // Same eye and orbit while the panel returns to half width, then a 250 ms reset.
    panel(50,40,false); // Bring the layout window back after the slider test.
    const auto shifting = sample(16ms);
    assert(shifting != farView);
    const auto wide = sample(650ms);
    centered(wide,168,600,.5f);
    auto eye = [](const auto& v, int row) {
        return -(v[row]*v[12] + v[row+1]*v[13] + v[row+2]*v[14]);
    };
    for (int row : {0,4,8}) {
        assert(std::abs(eye(shifting,row)-eye(farView,row)) < .01f);
        assert(std::abs(eye(wide,row)-eye(farView,row)) < .01f);
    }
    panel(click.x,click.y,false);
    panel(click.x,click.y,true);
    assert(preview.drag == -1);
    panel(click.x,click.y,false);
    assert(preview.orbit.height == 90 && preview.orbit.distance == 260);
    assert(sample(0ms) == wide);
    centered(sample(125ms),129,430,.5f);
    const auto reset = sample(125ms);
    centered(reset,90,260,.5f);
    assert(layout.fraction == .5f && slider == 1.f);
    assert(std::abs(eye(reset,8)-feet[2]-260) < .01f);
    // A reset from behind must go around the character, even for opposite endpoints.
    preview.orbit.yaw = cam::pi;
    preview.orbit.distance = 20;
    centered(sample(650ms),90,20,.5f);
    panel(click.x,click.y,true);
    panel(click.x,click.y,false);
    const auto halfway = sample(125ms);
    centered(halfway,90,140,.5f);
    assert(std::abs(std::abs(eye(halfway,0)-feet[0])-140) < .01f);
    assert(sample(125ms) == reset);
    ImGui::DestroyContext();

    preview.visibility(false,now);
    assert(preview.wanted(now) && sample(0ms) == reset);
    const auto closing = sample(100ms);
    assert(closing != reset && closing != native);
    preview.visibility(true,now);
    assert(sample(0ms) == closing);
    const auto reopening = sample(100ms);
    assert(reopening != closing && reopening != native && reopening != reset);
    preview.visibility(false,now);
    assert(sample(0ms) == reopening);
    const auto ending = sample(249ms);
    for (int i = 0; i < 12; ++i) assert(std::abs(ending[i]-native[i]) < .0001f);
    assert(preview.wanted(now) && sample(1ms) == native && !preview.wanted(now));
    preview.maintain(preview.wanted(now));
    assert(slot == original);
    preview.visibility(true,now);
    preview.maintain(preview.wanted(now));
    assert(slot == hook && sample(0ms) == native);
    const auto opening = sample(125ms);
    assert(opening != native && opening != reset);
    assert(sample(125ms) == reset);
    lens[0] = 21.f/9;
    lens[1] = 60;
    centered(sample(650ms),90,260,.5f);
    lens[1] = NAN;
    assert(sample(10ms) == native);
    lens[1] = 53;
    assert(sample(10ms) == native && sample(250ms) != native);
    preview.visibility(false,now);
    word(area + 0x8048) = top + 8;
    assert(sample(20ms) == native && !preview.wanted(now));
    word(area + 0x8048) = top;
    preview.visibility(true,now);
    assert(sample(0ms) == native && sample(250ms) != native);
    std::puts("PASS camera composition, reset, live transitions, reversal, release and invalidation");

    word(actor + 0x160) = 0;
    unchanged(caller);
    std::memcpy(reinterpret_cast<void*>(actor + 0x160), feet, sizeof feet);
    word(area + 0x8048) = top + 8;
    unchanged(caller);
    word(area + 0x8048) = top;
    word(top) = game + 0x2f108b0;
    unchanged(caller);
    word(top) = game + 0x1234;
    word(camera) = game + 0x3513ce8;
    unchanged(caller);
    word(camera) = game + cam::table;
    *reinterpret_cast<unsigned char*>(actor + 12) = 0;
    unchanged(caller);
    *reinterpret_cast<unsigned char*>(actor + 12) = 2;
    word(actor) = 0;
    unchanged(caller);
    word(actor) = game + 0x34a6d18;
    preview.publish(scene, nullptr, now);
    unchanged(caller);
    live.target_id = 0;
    preview.publish(scene, &live, now);
    unchanged(caller);
    live.target_id = 1;
    preview.publish(scene, &live, now);
    slot = game + 0x12000;
    unchanged(caller);
    preview.maintain(false);
    assert(slot == game + 0x12000 && preview.failed);
    cam::Preview conflict{game, preview.hook};
    conflict.maintain(true);
    assert(slot == game + 0x12000 && conflict.failed);
    slot = original;
    image[cam::native] ^= 1;
    cam::Preview patched{game, preview.hook};
    patched.maintain(true);
    assert(slot == original && patched.failed);
    VirtualFree(image, 0, MEM_RELEASE);
    std::puts("PASS front preview, native direction fallback, release, invalid targets, scene changes and conflicts");
}
}
