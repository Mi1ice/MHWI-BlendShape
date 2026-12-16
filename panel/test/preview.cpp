// Run the panel against the same equipment API implementation as the offline host.
#include "../../facial_expression/mapping/Mapping.hpp"
#include <imgui_internal.h>
#include "../../runtime/test/equipment_api_host.h"
#include "../View.hpp"

namespace n = facial_expression::native;
namespace m = facial_expression::mapping;
namespace g = facial_expression::geometry;

struct Sample {
    n::FaceFrame frame{};
    n::StandardFacePose standard{};
};

struct Source {
    uint64_t sequence{};
    unsigned calls{};
    n::Selection selected{};
    void SetTarget(n::Selection target) { selected = target; }
    n::PoseStatus Latest(uint64_t seen, Sample& sample) {
        ++calls;
        sample.frame.sequence = sequence;
        sample.frame.source.selection = selected;
        return n::CheckFaceFrame(sample.frame, n::PoseStatus::Ready, sample.frame.source, {}, seen, 0, 100);
    }
};

static bool reject;
static uint32_t lastWriteCount;
static int writeBatch(const MHWI_EquipmentWrite* writes, uint32_t count, uint32_t* part) {
    lastWriteCount = count;
    return reject ? MHWI_GROUP_REJECTED : MHWI_SetEquipmentKeys(writes, count, part);
}

static void checkWeightScrolling() {
    morphgui::View view;
    view.expressions.session.emplace(morphgui::execution::EquipmentApi{});
    for (uint32_t i = 0; i < 100; ++i) {
        view.preview.keys.push_back({std::to_string(i), {{0, i}}});
        view.weights.push_back(morphgui::View::Weight{.5f, false});
        view.filtered.push_back(i);
    }
    // An unloaded first row must not determine the height of the editable rows.
    view.weights.front().reset();
    for (bool narrow : {false, true, false}) {
        for (int frame = 0; frame < 5; ++frame) {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({860, 420});
            ImGui::Begin("weight scrolling");
            const auto id = ImGui::GetID("shape-keys");
            view.rows();
            auto* table = ImGui::TableFindByID(id);
            assert(table);
            // Resize the columns without relying on the platform mouse drag threshold.
            table->Columns[0].StretchWeight = narrow ? 7.f : 1.f;
            table->Columns[1].StretchWeight = 1.f;
            auto* child = table->InnerWindow;
            ImGui::SetScrollY(child, child->ScrollMax.y);
            if (frame == 4) {
                assert(child->Scroll.y == child->ScrollMax.y && view.limit == view.filtered.size());
                const float height = ImGui::GetFrameHeight() + (narrow ? ImGui::GetFrameHeightWithSpacing() : 0.f);
                assert(table->RowPosY2 - table->RowPosY1 == height + 2 * ImGui::GetStyle().CellPadding.y);
                assert(table->RowPosY1 + height <= child->InnerRect.Max.y);
            }
            ImGui::End();
            ImGui::Render();
        }
    }
    std::puts("PASS last editable row remains visible after narrowing and widening the weight column");
}

static void checkInstallRetries() {
    using namespace std::chrono_literals;
    using Expressions = morphgui::Expressions;
    Expressions state;
    Expressions::Clock::time_point now{};
    state.finishInstall(false, true, now);
    for (const auto delay : {2s, 8s, 20s, 30s, 60s}) {
        now += delay;
        assert(!state.takeAutoRetry(true, now - 1ms));
        assert(state.takeAutoRetry(true, now));
        state.finishInstall(false, true, now);
    }
    assert(state.autoRetries == 5 && !state.takeAutoRetry(true, now + 1h));
    state.finishInstall(false, true, now + 1h);
    assert(!state.takeAutoRetry(true, now + 2h));

    Expressions paused;
    paused.finishInstall(false, true, now);
    assert(!paused.takeAutoRetry(false, now + 1s));
    now += 1h;
    assert(!paused.takeAutoRetry(true, now));
    assert(paused.takeAutoRetry(true, now + 1s));
    paused.finishInstall(false, true, now + 1s);
    // A manual failure restarts the 8-second delay without changing the budget.
    paused.finishInstall(false, true, now + 4s);
    assert(paused.autoRetries == 1 && !paused.takeAutoRetry(true, now + 11999ms));
    assert(paused.takeAutoRetry(true, now + 12s));
    paused.finishInstall(true, false, now + 12s);
    assert(!paused.takeAutoRetry(true, now + 1h));
    paused.finishInstall(false, false, now + 12s);
    assert(!paused.takeAutoRetry(true, now + 1h));
    std::puts("PASS five installation retries, pause, manual restart, exhaustion and terminal states");
}

int wmain(int argc, wchar_t** argv) {
    checkInstallRetries();
    assert(argc == 3); // packed index, fresh working directory
    std::ifstream index{std::filesystem::path(argv[1])};
    installed_equipment.packed.read(index);
    const std::filesystem::path dir(argv[2]);
    assert(std::filesystem::create_directories(dir));
    installed_equipment.native = dir / "nativePC";
    const char* model = "pl/f_equip/pl024_0000/wst/mod/f_wst024_0000.mod3";
    const auto file = std::filesystem::path(installed_equipment.native / model).replace_extension(".mhwishape");
    std::filesystem::create_directories(file.parent_path());
    const std::string header = "0 1 6 0 0 2636 6981 3574 15360 684224 158994 32 "
        "d341761ea86f928d331e260d579c74ec4d9ba563ea7ebe0825d9d02c2a1ac3ba "
        "50b6d5aa41f4ce616f984df953fbd8064fa58dc5395690451d33d2f72ee0c240 ";
    const std::string first = "0 0 0 0 0 0 0 817 2316 684224 158994 32 "
        "ca8b5255c1845dbc56bb8ab577ab3a422b3c7494c1720bf2d8b5453ad6d28664 "
        "45bf9698e3868f650d8118e7c4dc473b0fe72ce6a3b2a50dbfd7077ea9f6092b "
        "4\n\"眉\" all 0 1 0\nend\n\"AA\" all 1 0 0\nend\n\"加宽\" all 2 0 0\nend\n\"aa\" all 3 0 0\nend\n";
    auto fixture = [&](const std::string& keys) { write_fixture(file, {{0, first}, {1, header + keys}}); };
    fixture("1\n\"加宽\" all 2 0 0\nend\n");
    discover_installed_equipment();
    init_player();
    equip(0x550000, model, {1, 0, 0, 0, 0, 0, 1}, MHWI_WAIST);
    MHWI_EquipmentInfo waist{};
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist));
    assert(MHWI_SetEquipmentKey(waist.generation, 1, 0, .6f));
    panel::Preview preview;
    assert(!preview.api.connect(nullptr));
    assert(!preview.api.at && !preview.api.snapshot);
    assert(preview.api.connect(GetModuleHandleW(nullptr)));
    MHWI_CharacterSnapshot firstRound{};
    assert(preview.api.snapshot(&firstRound) && firstRound.equipment[MHWI_WAIST].generation == waist.generation);
    std::puts("PASS late Runtime connects and discovers wear before any window opens");
    assert(preview.select(waist, 1));
    assert(preview.keys.size() == 1 && preview.keys[0].name == "加宽");
    float weight{};
    assert(preview.read(0, weight) && weight == .6f);
    std::puts("PASS first panel read sees independent writer's 0.6");
    assert(preview.set(0, .8f) == MHWI_GROUP_ACCEPTED);
    preview = {};
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 0, &weight) && weight == .8f);
    assert(preview.api.connect(GetModuleHandleW(nullptr)));
    assert(preview.select(waist, 1));
    assert(preview.read(0, weight) && weight == .8f);
    std::puts("PASS adjust to 0.8, close and reopen");
    fixture("2\n\"收紧\" all -1 0 0\nend\n\"加宽\" all 6 0 0\nend\n");
    assert(preview.reload() == MHWI_PREVIEW_LOADED);
    assert(preview.set(0, 1.f) != MHWI_GROUP_ACCEPTED);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist));
    assert(preview.select(waist, 1));
    assert(preview.keys.size() == 2 && preview.keys[0].name == "收紧" && preview.keys[1].name == "加宽");
    assert(preview.read(0, weight) && weight == 0);
    assert(preview.read(1, weight) && weight == .8f);
    std::ofstream(file) << "truncated";
    assert(preview.reload() == MHWI_PREVIEW_RETAINED_INVALID);
    assert(preview.read(1, weight) && weight == .8f);
    std::filesystem::remove(file);
    assert(preview.reload() == MHWI_PREVIEW_RETAINED_UNREADABLE);
    assert(preview.read(1, weight) && weight == .8f);
    std::puts("PASS reordered reload retains named key, invalid and unreadable retain the preview");

    // A different caller reloads between displaying the controls and submitting an edit.
    morphgui::View view;
    view.connected = true;
    view.part = MHWI_WAIST;
    view.preview.api = preview.api;
    view.preview.api.write = writeBatch;
    view.refreshPreview();
    auto& state = view.expressions;
    Source source;
    Sample sample;
    for (const auto& bone : g::bones) {
        sample.standard.pose.functions[bone.function] = bone.index;
        auto& local = sample.standard.pose.bones[bone.index];
        local.function = bone.function;
        local.parent = bone.parentSlot == 255 ? n::noParent : g::bones[bone.parentSlot].index;
        local.rotation[3] = 1;
        local.scale = {1, 1, 1};
        local.valid = n::completeTransform;
        sample.standard.chainComplete[bone.index] = 1;
    }
    auto tick = [&](bool available = true) { return state.update(view.preview.api, source, sample, available); };
    state.enumerate = true;
    assert(!tick());
    assert(view.mesh == panel::allMeshes && view.preview.keys.size() == 5);
    assert(view.preview.keys[2].name == "加宽" && view.preview.keys[2].members.size() == 2);
    assert(view.weights[2] && view.weights[2]->mixed);
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 0, 2, &weight) && weight == 0);
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 1, &weight) && weight == .8f);
    strcpy_s(view.search, "aA");
    view.filterKeys();
    assert((view.filtered == std::vector<uint32_t>{1, 3}));
    strcpy_s(view.search, "宽");
    view.filterKeys();
    assert(view.filtered == std::vector<uint32_t>{2});
    reject = true;
    view.edit(view.filtered.front(), .5f);
    assert(!tick() && lastWriteCount == 2);
    view.refreshPreview();
    assert(view.weights[2]->mixed);
    reject = false;
    view.edit(view.filtered.front(), .8f);
    assert(!tick() && lastWriteCount == 2);
    view.refreshPreview();
    assert(!view.weights[2]->mixed && view.weights[2]->value == .8f);
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 0, 0, &weight) && weight == 0);
    view.search[0] = '\0';
    view.mesh = 1;
    view.refreshPreview();
    assert(view.filtered.size() == 2);
    std::puts("PASS default merged keys, exact names, search, mixed values and one grouped write");
    const m::Target lid{MHWI_WAIST, 1, model, "加宽"}, mouth{MHWI_WAIST, 0, model, "眉"};
    {
        auto legacy = preview.api;
        assert(!legacy.connect(GetModuleHandleW(nullptr), [](HMODULE module, LPCSTR name) -> FARPROC {
            return std::strcmp(name, "MHWI_GetCharacterSnapshot") ? GetProcAddress(module, name) : nullptr;
        }));
        assert(!legacy.snapshot && !legacy.at && !legacy.write && !legacy.wear && !source.calls);
        std::puts("PASS missing snapshot requires Runtime update, no manual fallback");
    }
    auto& session = *state.session;
    state.post([&] {
        state.enable(true);
        assert(session.Bind({lid, m::Rule::BlinkLeft, .375}) == m::BindResult::Added);
        assert(session.Bind({mouth, m::Rule::MouthOpen}) == m::BindResult::Added);
    });
    assert(tick() && source.calls == 1 && !session.HasControl());
    state.measure = true;
    ++source.sequence;
    assert(tick() && session.Controls(view.wear, lid) && session.Controls(view.wear, mouth));
    assert(session.Last().sequence == 1 && state.counters.samples == 1 && state.counters.batches == 1);
    const auto& signals = session.Last().signals;
    assert(session.Entries()[1].mapped.weight == std::min(signals.jawOpen.value, signals.lipOpen.value));
    const float driven = float(signals.blinkLeft.value * .375);
    view.edit(1, .9f);
    view.edit(0, .3f);
    assert(tick() && state.counters.samples == 1 && state.counters.batches == 1);
    assert(view.preview.read(1, weight) && weight == driven);
    assert(view.preview.read(0, weight) && weight == .3f);
    view.mesh = panel::allMeshes;
    view.refreshPreview();
    assert(view.controlled(2));
    view.edit(2, .9f);
    assert(tick() && std::strstr(view.notice, "自动控制"));
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 0, 2, &weight) && weight == .8f);
    view.mesh = 1;
    view.refreshPreview();
    std::puts("PASS direct binding, multi-target mapping, duplicate pose, manual lock and independent key");
    state.post([&] { state.enable(false); });
    reject = true;
    assert(tick() && session.Entries()[0].restoring && session.Entries()[0].writeFailed);
    reject = false;
    view.edit(1, .1f);
    assert(!tick() && !session.HasControl());
    assert(std::strstr(view.notice, "待恢复"));
    assert(view.preview.read(1, weight) && weight == .8f);
    view.edit(1, .4f);
    assert(!tick() && view.preview.read(1, weight) && weight == .4f);
    state.enable(true);
    ++source.sequence;
    assert(tick() && session.HasControl());
    assert(!tick(false) && view.preview.read(1, weight) && weight == .4f);
    std::puts("PASS failed restore retains lock after disable, retry, manual edit and controlled stop");
    view.edit(1, .8f);
    assert(!tick());
    view.mesh = panel::allMeshes;
    view.refreshPreview();
    assert(view.weights[2] && !view.weights[2]->mixed);
    view.edit(2, .2f);
    fixture("1\n\"加宽\" all 3 0 0\nend\n");
    assert(MHWI_ReloadEquipmentPreviewChecked(waist.generation, 1) == MHWI_PREVIEW_LOADED);
    assert(!tick());
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist));
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 0, &weight) && weight == .8f);
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 0, 2, &weight) && weight == .8f);
    std::puts("PASS automatic control and expired selection block the entire merged edit");

    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1000, 700);
    unsigned char* pixels{};
    int width{}, height{};
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    auto expectStaleNotice = [&](const char* filename) {
        const auto transcript = dir / filename;
        view.refreshPreview();
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(ImVec2(850, 600));
        ImGui::Begin("preview");
        ImGui::LogToFile(-1, transcript.u8string().c_str());
        view.draw();
        ImGui::LogFinish();
        ImGui::End();
        ImGui::Render();
        std::ifstream log(transcript);
        const std::string text{std::istreambuf_iterator<char>(log), {}};
        assert(text.find("选择已过期，请重新选择目标。") != std::string::npos);
    };
    expectStaleNotice("after-reload.txt");
    assert(MHWI_SetEquipmentKey(waist.generation, 0, 2, .25f));
    view.notice = "";
    auto equipmentPage = [&] {
        view.refreshPreview();
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(850, 600));
        ImGui::Begin("equipment");
        const auto origin = ImGui::GetCursorScreenPos();
        view.equipment();
        ImGui::End();
        ImGui::Render();
        assert(!tick());
        return origin;
    };
    const auto equipmentOrigin = equipmentPage();
    const auto searchY = equipmentOrigin.y + 2 * ImGui::GetFrameHeightWithSpacing() + ImGui::GetTextLineHeightWithSpacing();
    auto clickEquipment = [&](float x, float y) {
        io.AddMousePosEvent(equipmentOrigin.x + x, y);
        equipmentPage();
        io.AddMouseButtonEvent(0, true);
        equipmentPage();
        io.AddMouseButtonEvent(0, false);
        equipmentPage();
    };
    clickEquipment(750, searchY + 6);
    io.AddInputCharactersUTF8("宽");
    equipmentPage();
    assert(view.filtered == std::vector<uint32_t>{2} && view.weights[2]->mixed);
    const auto tableY = searchY + ImGui::GetFrameHeightWithSpacing();
    const auto rowY = tableY + ImGui::GetTextLineHeight() + 3 * ImGui::GetStyle().CellPadding.y + 6;
    clickEquipment(500, rowY);
    assert(lastWriteCount == 2 && !view.weights[2]->mixed);
    assert(view.weights[2]->value != .25f && view.weights[2]->value != .8f);
    assert(MHWI_SetEquipmentKey(waist.generation, 0, 2, 0));
    clickEquipment(800, rowY);
    io.AddInputCharactersUTF8("0");
    equipmentPage();
    assert(view.weights[2]->mixed);
    io.AddKeyEvent(ImGuiKey_Enter, true);
    equipmentPage();
    io.AddKeyEvent(ImGuiKey_Enter, false);
    equipmentPage();
    assert(!view.weights[2]->mixed && view.weights[2]->value == 0);
    std::puts("PASS ImGui search, slider and numeric input update both meshes after key reorder");
    // Exercise the real widgets with ImGui input and the worker command queue.
    state.enumerate = true;
    assert(!tick());
    assert(session.Unbind(mouth));
    assert(session.Bind({mouth, m::Rule::LipOpen}) == m::BindResult::Added);
    float retryOffset{};
    auto page = [&](bool picker, const char* transcript = nullptr) {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(ImVec2(850, 600));
        ImGui::Begin("expressions");
        const auto origin = ImGui::GetCursorScreenPos();
        retryOffset = ImGui::GetFrameHeightWithSpacing() + ImGui::GetTextLineHeightWithSpacing();
        if (transcript) ImGui::LogToFile(-1, transcript);
        if (picker) morphgui::expressionCombo(state, m::Rule::BlinkRight);
        else morphgui::expressionPage(state);
        if (transcript) ImGui::LogFinish();
        ImGui::End();
        ImGui::Render();
        tick();
        return origin;
    };
    auto click = [&](bool picker, float offset = 0) {
        const auto pos = page(picker);
        io.AddMousePosEvent(pos.x + 6, pos.y + offset + 6);
        page(picker);
        io.AddMouseButtonEvent(0, true);
        page(picker);
        io.AddMouseButtonEvent(0, false);
        page(picker);
    };
    ++source.sequence;
    click(false);
    assert(state.enabled && session.Last().status);
    const auto transcript = dir / "expressions.txt";
    page(false, transcript.u8string().c_str());
    std::ifstream log(transcript);
    const std::string text{std::istreambuf_iterator<char>(log), {}};
    const auto left = text.find("BlinkLeft"), right = text.find("BlinkRight"), lip = text.find("LipOpen");
    assert(left < right && right < lip && lip != std::string::npos);
    assert(text.find("加宽", left) < right && text.find("眉", lip) != std::string::npos);
    assert(text.find("未请求", right) < lip && text.find("未请求", lip) == std::string::npos);
    for (const auto* hidden : {"JawOpen", "MouthOpen", "下颌张开", "完整张嘴", "几何测量", "绑定目标"})
        assert(text.find(hidden) == std::string::npos);
    std::puts("PASS ImGui shows only BlinkLeft, BlinkRight and LipOpen with their bound keys");
    using Installation = morphgui::Expressions::Installation;
    state.installation = Installation::Failed;
    click(false, retryOffset);
    assert(state.installation == Installation::Failed);
    state.finishInstall(false, true, morphgui::Expressions::Clock::now());
    page(false);
    assert(state.installation == Installation::CreateFailed);
    click(false, retryOffset);
    assert(state.installation == Installation::Pending && state.autoRetries == 0);
    state.autoRetries = state.retrySeconds.size();
    state.finishInstall(false, true, morphgui::Expressions::Clock::now());
    click(false, retryOffset);
    assert(state.installation == Installation::Pending && state.autoRetries == 5);
    std::puts("PASS ImGui manual retry during countdown and after exhaustion");
    click(false);
    assert(!state.enabled);
    click(true);
    assert(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));
    page(true);
    io.AddInputCharactersUTF8("AA");
    page(true);
    const auto& style = ImGui::GetStyle();
    const auto firstKey = ImGui::GetFrameHeight() + style.WindowPadding.y + ImGui::GetFrameHeightWithSpacing()
        + 2 * (ImGui::GetTextLineHeightWithSpacing() + style.SeparatorTextPadding.y);
    click(true, firstKey);
    const m::Target rightLid{MHWI_WAIST, 0, model, "AA"};
    assert(session.Entries().size() == 3 && session.Entries().back().binding.target == rightLid);
    click(true, firstKey);
    assert(session.Entries().size() == 2);
    std::puts("PASS ImGui toggle, search, bind and unbind directly in the picker");
    auto closePicker = [&] {
        io.AddMousePosEvent(io.DisplaySize.x - 1, io.DisplaySize.y - 1);
        page(true);
        io.AddMouseButtonEvent(0, true);
        page(true);
        io.AddMouseButtonEvent(0, false);
        page(true);
        assert(!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));
    };
    closePicker();

    const auto oldWear = MHWI_EquipmentWear(waist.generation);
    assert(MHWI_SetEquipmentKey(waist.generation, 1, 0, .65f));
    state.enable(true);
    ++source.sequence;
    assert(tick() && session.Controls(oldWear, lid));
    fixture("2\n\"收紧\" all -1 0 0\nend\n\"加宽\" all 6 0 0\nend\n");
    assert(MHWI_ReloadEquipmentPreviewChecked(waist.generation, 1) == MHWI_PREVIEW_LOADED);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist) && MHWI_EquipmentWear(waist.generation) == oldWear);
    ++source.sequence;
    assert(tick() && session.Controls(oldWear, lid));
    state.enable(false);
    assert(!tick() && MHWI_GetEquipmentKeyWeight(waist.generation, 1, 1, &weight) && weight == .65f);
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 0, &weight) && weight == 0);
    std::puts("PASS same-wear reload restores the original by name after key reorder");

    state.enable(true);
    ++source.sequence;
    assert(tick() && session.Controls(oldWear, lid));
    view.refreshPreview();
    const auto otherModel = "pl/f_equip/pl001_0000/wst/mod/f_wst001_0000.mod3";
    equip(0x650000, otherModel, {1}, MHWI_WAIST);
    view.edit(0, .2f);
    const auto calls = source.calls;
    assert(tick() && !session.HasControl() && source.calls == calls);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist) && waist.mesh_count == 1);
    uint32_t count = 99;
    assert(MHWI_EquipmentMesh(waist.generation, 0, &count) && !count);
    expectStaleNotice("after-wear.txt");
    std::puts("PASS rejected edit remains visible after external reload or changing to gear with no keys");

    // The picker stays closed throughout the swap. Only a fresh pose can take control.
    equip(0x750000, model, {1, 0, 0, 0, 0, 0, 1}, MHWI_WAIST);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist));
    const auto newWear = MHWI_EquipmentWear(waist.generation);
    assert(newWear && newWear != oldWear);
    assert(MHWI_SetEquipmentKey(waist.generation, 1, 1, .55f));
    assert(tick() && !session.HasControl());
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 1, &weight) && weight == .55f);
    ++source.sequence;
    assert(tick() && session.Controls(newWear, lid) && session.Controls(newWear, mouth));
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 1, &weight) && weight == driven);
    assert(session.Unbind(lid) && tick() && !session.Controls(newWear, lid) && session.Controls(newWear, mouth));
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 1, &weight) && weight == .55f);
    std::puts("PASS unbound model stays idle, returning model takes control and restores only its own weight");

    // Search must select the second missing binding without removing the first one.
    const m::Target retained{MHWI_WAIST, 1, model, "收紧"};
    assert(session.Bind({retained, m::Rule::BlinkRight}) == m::BindResult::Added);
    assert(session.Bind({rightLid, m::Rule::BlinkRight}) == m::BindResult::Added);
    ++source.sequence;
    assert(tick() && session.Controls(newWear, rightLid) && session.Controls(newWear, retained));
    equip(0x850000, otherModel, {1}, MHWI_WAIST);
    assert(tick() && !session.HasControl());
    click(true);
    page(true);
    assert(state.slots[MHWI_WAIST].meshes.at(0).empty() && session.Entries().size() == 3);
    io.AddInputCharactersUTF8("AA");
    page(true);
    click(true, firstKey);
    assert(session.Entries().size() == 2 && !session.HasControl());
    closePicker();
    equip(0x950000, model, {1, 0, 0, 0, 0, 0, 1}, MHWI_WAIST);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist));
    const auto returned = MHWI_EquipmentWear(waist.generation);
    ++source.sequence;
    assert(tick() && session.Controls(returned, retained) && session.Controls(returned, mouth));
    assert(!session.Controls(returned, rightLid));
    std::puts("PASS remove a filtered unavailable binding and keep it unbound after re-equipping");

    fixture("1\n\"加宽\" all 6 0 0\nend\n");
    assert(MHWI_ReloadEquipmentPreviewChecked(waist.generation, 1) == MHWI_PREVIEW_LOADED);
    click(true);
    page(true);
    io.AddInputCharactersUTF8("收紧");
    page(true);
    click(true, firstKey);
    assert(session.Entries().size() == 1 && session.Controls(returned, mouth));
    std::puts("PASS remove a missing key after same-wear reload without releasing another binding");
    closePicker();
    checkWeightScrolling();
    ImGui::DestroyContext();
}
