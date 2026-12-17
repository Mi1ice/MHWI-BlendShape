// Included by preview.cpp. Use local memory for the build-specific slots and objects.
#include "../PreviewCamera.hpp"

namespace camera_test {
namespace cam = morphgui::camera;
using cam::Address;

void check() {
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
    auto unchanged = [&](Address site) {
        auto view = native;
        preview.apply(site, camera, view.data());
        assert(view == native);
    };
    for (int i = 0; i < 3; ++i) {
        preview.maintain(true);
        assert(slot == hook);
        unchanged(caller);
        preview.publish(scene, &live, cam::Clock::now());
        auto view = native;
        preview.apply(caller, camera, view.data());
        assert(!std::memcmp(view.data(), native.data(), 12 * sizeof(float)) && view[15] == 1);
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
    preview.publish(scene, &live, cam::Clock::now() - morphgui::visibility::lifetime);
    unchanged(caller);
    preview.publish(scene, &live, cam::Clock::now());
    unchanged(caller + 1);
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
    preview.publish(scene, nullptr, cam::Clock::now());
    unchanged(caller);
    live.target_id = 0;
    preview.publish(scene, &live, cam::Clock::now());
    unchanged(caller);
    live.target_id = 1;
    preview.publish(scene, &live, cam::Clock::now());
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
    std::puts("PASS preview camera framing, release, invalid targets, scene changes and conflicts");
}
}
