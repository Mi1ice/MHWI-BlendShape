#pragma once
#include "FaceHairHooks.hpp"
#include <DirectXMath.h>
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace morphgui::camera {
using visibility::Address;
using visibility::Clock;
using visibility::field;
using ViewFn = float* (*)(Address, float*);
constexpr Address table = 0x3497340, native = 0x1fa0cc0, call = 0x228ee0f;
constexpr unsigned char callBytes[]{0xff,0x90,0x10,1,0,0,0x48,0x8b,0xd0,0x8b,8,0x89,0x8b,0xf0,0,0};
constexpr unsigned char entryBytes[]{0x48,0x8b,0xc4,0x48,0x89,0x58,8,0x57,0x48,0x81,0xec,0x30,1,0,0,0xf3};

struct Scene {
    Address top{}, camera{};
    bool operator==(const Scene&) const = default;
};

inline Scene scene(Address game) {
    __try {
        const auto area = field(game, 0x51c42b8);
        if (!area || field(area) != game + 0x33f8078) return {};
        const auto depth = *reinterpret_cast<const unsigned*>(area + 0x803c);
        if (!depth || depth > 8) return {};
        const auto top = field(area, 0x8048 + 8 * (depth - 1));
        const auto type = top ? field(top) : 0;
        if (!type || type == game + 0x2f108b0) return {}; // Title and save previews.
        const auto system = field(game, 0x51c4400);
        if (!system || field(system) != game + 0x33f82a8 ||
            field(system, 0x50) != game + 0x350d160 ||
            *reinterpret_cast<const unsigned char*>(system + 0x70) != 1) return {};
        const auto camera = field(system, 0x58);
        if (camera && field(camera) == game + table) return {top, camera};
    } __except (visibility::accessFault(GetExceptionCode())) {}
    return {};
}

// Project Rotation * UnitZ onto the ground so the preview stays level.
inline bool forward(Address actor, float& fx, float& fz) {
    float q[4];
    __try {
        std::memcpy(q, reinterpret_cast<const void*>(actor + 0x170), sizeof q);
    } __except (visibility::accessFault(GetExceptionCode())) { return false; }
    const auto [x, y, z, w] = q;
    const float norm2 = x*x + y*y + z*z + w*w;
    if (!std::isfinite(norm2) || std::abs(norm2 - 1.f) > .01f) return false;
    fx = 2.f * (x*z + w*y);
    fz = w*w + z*z - x*x - y*y;
    const float length = std::sqrt(fx*fx + fz*fz);
    if (length < .001f) return false;
    fx /= length;
    fz /= length;
    return true;
}

struct Orbit {
    float yaw{}, pitch{}, height{90.f}, distance{260.f};
};

constexpr auto transition = std::chrono::milliseconds(250);
constexpr float pi = std::numbers::pi_v<float>;

// Orbit describes the eye around the character. Aim rotates the image at that eye,
// independently of the orbit, including the native camera's off-center framing.
struct Pose : Orbit {
    DirectX::XMFLOAT4 aim{0,0,0,1};

    DirectX::XMMATRIX basis() const {
        const float hx = std::sin(yaw), hz = std::cos(yaw);
        const float cp = std::cos(pitch), sp = std::sin(pitch);
        return DirectX::XMMatrixSet(hz,-hx*sp,hx*cp,0, 0,cp,sp,0, -hx,-hz*sp,hz*cp,0, 0,0,0,1);
    }

    void face(DirectX::XMMATRIX rotation) {
        using namespace DirectX;
        XMStoreFloat4(&aim, XMQuaternionNormalize(XMQuaternionRotationMatrix(XMMatrixTranspose(basis()) * rotation)));
    }

    void approach(const Pose& target, float t) {
        using namespace DirectX;
        if (t >= 1.f) { *this = target; return; }
        yaw += std::remainder(target.yaw - yaw, 2*pi) * t;
        pitch += (target.pitch - pitch) * t;
        height += (target.height - height) * t;
        distance += (target.distance - distance) * t;
        XMStoreFloat4(&aim, XMQuaternionNormalize(XMQuaternionSlerp(XMLoadFloat4(&aim), XMLoadFloat4(&target.aim), t)));
    }
};

struct Motion {
    bool shown{}, active{};
    Pose current{};
    Clock::time_point last{}, end{};

    void start(Clock::time_point now) {
        last = now;
        end = now + transition;
    }

    bool needed(Clock::time_point now) const {
        return shown || (active && now < end);
    }

    void advance(const Pose& target, Clock::time_point now) {
        if (now <= last) return;
        if (last < end) {
            // Remaining fraction of a smoothstep. Re-evaluate the destination as the game moves.
            auto remaining = [&](Clock::time_point time) {
                using Seconds = std::chrono::duration<float>;
                const float u = std::max(0.f, Seconds(end-time).count() / Seconds(transition).count());
                return u*u*(3-2*u);
            };
            current.approach(target, 1.f - remaining(now) / remaining(last));
        } else {
            const float dt = std::chrono::duration<float>(now-last).count();
            current.approach(target, 1.f - std::exp(-dt / .032f));
        }
        last = now;
    }
};

inline bool frame(Address game, Address actor, Address camera, float* view, const Orbit& orbit,
                  float panelFraction, Motion& motion, Clock::time_point now, bool& interactive) {
    using namespace DirectX;
    __try {
        if (field(actor) != game + 0x34a6d18 ||
            !(*reinterpret_cast<const unsigned char*>(actor + 12) & 0x0e)) return false;
        const auto feet = reinterpret_cast<const float*>(actor + 0x160);
        const float x = feet[0], y = feet[1], z = feet[2];
        const auto lens = reinterpret_cast<const float*>(camera + 0x140);
        const float aspect = lens[0], fov = lens[1];
        if (!(aspect > 0 && std::isfinite(aspect) && fov > 0 && fov < 180)) return false;
        const auto original = XMLoadFloat4x4(reinterpret_cast<const XMFLOAT4X4*>(view));
        const auto center = XMVectorSet(x, y+90.f, z, 1);
        const auto delta = XMVector3Transform(center, original);
        if (!XMVector3InBounds(delta, XMVectorReplicate(2000.f))) return false;
        auto rotation = original;
        rotation.r[3] = XMVectorSet(0,0,0,1);
        Pose target;
        if (!motion.active || !motion.shown) {
            // Recover the actual eye relative to the torso, not the game's distant look-at point.
            const auto eye = XMVector3TransformNormal(XMVectorNegate(delta), XMMatrixTranspose(rotation));
            target.distance = XMVectorGetX(XMVector3Length(eye));
            if (!(target.distance > .001f)) return false;
            target.yaw = std::atan2(XMVectorGetX(eye), XMVectorGetZ(eye));
            target.pitch = std::asin(std::clamp(XMVectorGetY(eye)/target.distance, -1.f, 1.f));
            target.face(rotation);
            if (!motion.active) {
                motion.current = target;
                motion.start(now);
                return true; // First sample is exactly the native view.
            }
        } else {
            // The center projects to NDC x = panel width / screen width.
            const float shift = -std::atan(panelFraction * aspect * std::tan(fov*pi/360.f));
            float fx, fz;
            if (forward(actor, fx, fz)) {
                static_cast<Orbit&>(target) = orbit;
                target.yaw += std::atan2(fx, fz);
                XMStoreFloat4(&target.aim, XMQuaternionRotationNormal(g_XMIdentityR1, shift));
                interactive = true;
            } else {
                target.yaw = std::atan2(view[2],view[10]);
                target.pitch = std::asin(std::clamp(view[6],-1.f,1.f));
                target.face(rotation * XMMatrixRotationY(shift));
            }
        }
        motion.advance(target, now);
        const auto& p = motion.current;
        const auto result = XMMatrixTranslation(-x,-y-p.height,-z) * p.basis() *
            XMMatrixTranslation(0,0,-p.distance) * XMMatrixRotationQuaternion(XMLoadFloat4(&p.aim));
        XMStoreFloat4x4(reinterpret_cast<XMFLOAT4X4*>(view), result);
        return true;
    } __except (visibility::accessFault(GetExceptionCode())) { return false; }
}

struct Preview {
    Address game;
    ViewFn hook;
    bool installed{}, failed{}; // Worker only. Never chain to or replace another hook.
    SRWLOCK gate = SRWLOCK_INIT;
    Scene bound{};
    Address actor{};
    Clock::time_point until{};
    Orbit orbit{};
    Motion motion{};
    float panelFraction{1.f/3};
    int drag{-1};
    Clock::time_point interactiveUntil{};

    void visibility(bool shown, Clock::time_point now = Clock::now()) {
        AcquireSRWLockExclusive(&gate);
        if (!motion.needed(now) || now >= until) motion.active = false;
        motion.shown = shown;
        motion.start(now);
        orbit = {};
        drag = -1;
        interactiveUntil = {};
        ReleaseSRWLockExclusive(&gate);
    }

    bool wanted(Clock::time_point now = Clock::now()) {
        AcquireSRWLockShared(&gate);
        const bool result = motion.needed(now);
        ReleaseSRWLockShared(&gate);
        return result;
    }

    bool matches(Address expected) const {
        __try {
            return field(game + table, 34 * sizeof(Address)) == expected &&
                !std::memcmp(reinterpret_cast<void*>(game + call), callBytes, sizeof callBytes) &&
                !std::memcmp(reinterpret_cast<void*>(game + native), entryBytes, sizeof entryBytes);
        } __except (visibility::accessFault(GetExceptionCode())) { return false; }
    }

    void publish(Scene next = {}, const MHWI_CharacterSnapshot* live = nullptr, Clock::time_point checked = {}) {
        AcquireSRWLockExclusive(&gate);
        const auto nextActor = live && live->target_id ? live->player_address : 0;
        if (!nextActor || nextActor != actor || next != bound) {
            motion.active = false;
            orbit = {};
            drag = -1;
            interactiveUntil = {};
        }
        bound = next;
        actor = nextActor;
        until = checked + visibility::lifetime;
        ReleaseSRWLockExclusive(&gate);
    }

    void maintain(bool open) {
        if (failed || (!open && !installed)) return;
        const auto original = game + native, ours = reinterpret_cast<Address>(hook);
        auto slot = reinterpret_cast<void**>(game + table) + 34;
        bool unsafe{};
        if (open && !installed && matches(original)) {
            installed = visibility::replaceSlot(slot, reinterpret_cast<void*>(original),
                reinterpret_cast<void*>(ours), unsafe);
        }
        if (open && installed && !unsafe && matches(ours)) return;
        publish();
        failed = open;
        if (installed || unsafe) {
            if (!visibility::replaceSlot(slot, reinterpret_cast<void*>(ours),
                reinterpret_cast<void*>(original), unsafe) || unsafe) failed = true;
            installed = false;
        }
    }

    void apply(Address caller, Address camera, float* view, Clock::time_point now = Clock::now()) {
        if (caller != game + call + 6 || !camera || !view || !TryAcquireSRWLockExclusive(&gate)) return;
        bool interactive{};
        motion.active = actor && bound.camera == camera && now < until && motion.needed(now) &&
            matches(reinterpret_cast<Address>(hook)) && scene(game) == bound &&
            frame(game, actor, camera, view, orbit, panelFraction, motion, now, interactive);
        interactiveUntil = interactive ? now + visibility::lifetime : Clock::time_point{};
        if (!interactive) drag = -1;
        ReleaseSRWLockExclusive(&gate);
    }

    // Called inside the panel window. ImGui drops hover during a drag that began outside.
    void controls(Clock::time_point now = Clock::now()) {
        const auto& io = ImGui::GetIO();
        const auto panel = ImGui::GetCurrentWindow()->Rect();
        const auto* viewport = ImGui::GetMainViewport();
        const ImVec2 corner{viewport->WorkPos.x + viewport->WorkSize.x - 12, viewport->WorkPos.y + 12};
        constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
            ImGuiWindowFlags_AlwaysAutoResize;
        ImGui::SetNextWindowPos(corner, ImGuiCond_Always, {1,0});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0,0});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1,1});
        ImGui::Begin("##camera-tools", nullptr, flags | ImGuiWindowFlags_NoBackground);
        const bool reset = ImGui::Button("重置镜头");
        ImGui::Button("镜头控制");
        const bool help = ImGui::IsItemHovered();
        const bool overTools = ImGui::GetCurrentWindow()->Rect().Contains(io.MousePos);
        ImGui::End();
        ImGui::PopStyleVar(2);
        if (help && ImGui::BeginTooltip()) {
            ImGui::TextUnformatted("左键左右拖动\n左键上下拖动\n中键上下拖动\n鼠标滚轮");
            ImGui::SameLine(0, 16);
            ImGui::TextUnformatted("水平环绕\n调整俯仰\n垂直平移\n拉近拉远");
            ImGui::EndTooltip();
        }
        const bool outside = !io.WantCaptureMouse && !ImGui::IsAnyItemActive() &&
            !overTools && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) &&
            !panel.Contains(io.MousePos) && ImRect({0,0}, io.DisplaySize).Contains(io.MousePos);
        AcquireSRWLockExclusive(&gate);
        if (io.DisplaySize.x > 0) panelFraction = panel.GetWidth() / io.DisplaySize.x;
        if (reset) {
            orbit = {};
            motion.start(now);
            drag = -1;
        } else if (!outside || now >= until || now >= interactiveUntil) drag = -1;
        else {
            if (drag >= 0 && !io.MouseDown[drag]) drag = -1;
            if (drag < 0) {
                if (io.MouseClicked[ImGuiMouseButton_Left]) drag = ImGuiMouseButton_Left;
                else if (io.MouseClicked[ImGuiMouseButton_Middle]) drag = ImGuiMouseButton_Middle;
            } else if (drag == ImGuiMouseButton_Left) {
                constexpr float speed = pi / 360.f;
                orbit.yaw = std::remainder(orbit.yaw - io.MouseDelta.x * speed, 2*pi);
                orbit.pitch = std::clamp(orbit.pitch + io.MouseDelta.y * speed, -pi/2, pi/2);
            } else {
                orbit.height -= io.MouseDelta.y * orbit.distance * .001f;
            }
            if (io.MouseWheel && !ImGui::GetCurrentContext()->WheelingWindow)
                orbit.distance = std::clamp(orbit.distance * std::pow(.85f, io.MouseWheel), 20.f, 600.f);
            if (drag >= 0 || io.MouseWheel) motion.end = {};
        }
        ReleaseSRWLockExclusive(&gate);
    }
};
}
