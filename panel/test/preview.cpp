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
    n::PoseStatus status{n::PoseStatus::Ready};
    int64_t ticks{INT64_MAX};
    bool trace{};
    n::Selection selected{};
    void SetTarget(n::Selection target) { selected = target; }
    n::PoseStatus Latest(uint64_t seen, Sample& sample) {
        ++calls;
        if (trace) std::printf("Latest seen=%llu sequence=%llu status=%d\n", seen, sequence, int(status));
        sample.frame.ticks = ticks;
        sample.frame.sequence = sequence;
        sample.frame.source.selection = selected;
        return n::CheckFaceFrame(sample.frame, status, sample.frame.source, {}, seen, ticks, 100);
    }
};

static bool reject;
static uint64_t refusedWaist{};
static uint32_t lastWriteCount, rejectMesh = UINT32_MAX;
struct Batch { std::vector<MHWI_EquipmentWrite> members; int result; };
static std::vector<Batch> writes;
static int writeBatch(const MHWI_EquipmentWrite* batch, uint32_t count, uint32_t* part) {
    lastWriteCount = count;
    const bool refused = std::ranges::any_of(std::span(batch, count),
        [](const auto& item) { return item.handle == refusedWaist; });
    if (refused && part) *part = MHWI_WAIST;
    const int result = refused || reject || batch->mesh == rejectMesh ? MHWI_GROUP_REJECTED : MHWI_SetEquipmentKeys(batch, count, part);
    writes.push_back({{batch, batch + count}, result});
    std::printf("batch result=%d", result);
    for (const auto& w : writes.back().members) {
        float value{};
        const int read = MHWI_GetEquipmentKeyWeight(w.handle, w.mesh, w.key, &value);
        std::printf(" [%llu/%u/%u %.6g read=%d:%.6g]", w.handle, w.mesh, w.key, w.weight, read, value);
    }
    std::puts("");
    return result;
}

namespace cfg = panel::config;
using cfg::Error;
static const cfg::File gear{MHWI_WAIST, "pl/f_equip/pl024_0000/wst/mod/f_wst024_0000.mod3"};
static const cfg::Key wide0{0, "加宽"}, wide1{1, "加宽"}, tight{1, "收紧"};

static cfg::Document readConfig(const cfg::Files& files, const cfg::File& file) {
    cfg::Document value;
    assert(files.load(file, value) == Error::None);
    return value;
}

static void seed(const cfg::Files& files, const cfg::File& file, const cfg::Equipment& data) {
    std::string bytes;
    assert(cfg::encode(file, {data}, bytes) == Error::None);
    assert(files.save(file, readConfig(files, file).original, bytes) == Error::None);
}

static float request(uint64_t handle, unsigned mesh, unsigned key) {
    float value{};
    assert(MHWI_GetEquipmentKeyWeight(handle, mesh, key, &value));
    return value;
}

static unsigned failMesh = UINT32_MAX;
// Small fixtures without an ImGui frame fit entirely on one page.
static void showPage(morphgui::View& view) {
    assert(view.preview.handle);
    view.visible = view.filtered;
    view.readVisible(morphgui::View::Clock::now());
}

static int queryStatus(uint64_t handle, uint32_t mesh, uint32_t* status) {
    return mesh != failMesh && MHWI_EquipmentMeshStatus(handle, mesh, status);
}

// Isolated working directory, no ImGui context. The two additional fixtures
// need only a name catalogue and real Runtime requests, no draw data.
static void checkManual(const cfg::fs::path& root, const panel::EquipmentApi& api) {
    const cfg::File other{MHWI_WAIST, "pl/f_equip/b/wst/mod/b.mod3"};
    const cfg::File body{MHWI_BODY, "pl/f_equip/c/body/mod/c.mod3"};
    for (const auto& file : {other, body}) {
        auto& data = installed_equipment.previews[{file.model, 0}].data;
        data.slot = file.part == MHWI_BODY ? "body" : "waist";
        data.geometry.record = 0;
        data.keys.emplace_back().name = "AA";
    }
    auto wearA = [] { equip(0xa50000, gear.model.c_str(), {1,0,0,0,0,0,1,1}, MHWI_WAIST); };
    auto wearB = [&] { equip(0xb50000, other.model.c_str(), {1}, MHWI_WAIST); };
    equip(0xc50000, body.model.c_str(), {1});
    wearA();
    assert(cfg::fs::create_directory(root));
    cfg::Files files{root};
    std::string off;
    assert(cfg::encode(cfg::preferences, {{}, false}, off) == Error::None);
    assert(files.save(cfg::preferences, {}, off) == Error::None);
    cfg::Equipment original{{{wide0, 0.f}, {wide1, .7f}, {tight, .2f}, {{2, "缺项"}, .3f}},
                            {{wide0, cfg::Rule::BlinkLeft}}, true};
    seed(files, gear, original);
    seed(files, other, {{{{0, "AA"}, .4f}}});
    seed(files, body, {{{{0, "AA"}, .8f}}});
    const auto before = readConfig(files, gear).original;
    morphgui::View view;
    auto& config = view.configuration;
    Source source;
    Sample sample;
    std::recursive_mutex gui;
    auto reset = [&] {
        config = {};
        view.expressions.session.reset();
        view.preview = {};
        view.mesh = panel::allMeshes;
        view.part = MHWI_WAIST;
        view.preview.api = api;
        view.preview.api.write = writeBatch;
        view.preview.api.status = queryStatus;
    };
    auto tick = [&](bool visible = false) {
        config.flush(files, GetTickCount64(), view.discardQueued);
        config.discover(files, GetTickCount64(), api.snapshot, [](const auto&) {});
        morphgui::Expressions::Lock lock(gui);
        view.refresh = visible;
        assert(!view.update(lock, source, sample, true));
        if (visible && view.preview.handle) showPage(view);
    };
    auto handle = [&] { return config.current(MHWI_WAIST)->id.generation; };
    auto weights = [&](float a, float b) {
        assert(request(handle(), 0, 2) == a && request(handle(), 1, 0) == b);
    };
    reset();
    MHWI_EquipmentInfo info{};
    assert(api.at(MHWI_WAIST, &info));
    assert(MHWI_SetEquipmentKey(info.generation, 0, 2, .9f) && MHWI_SetEquipmentKey(info.generation, 0, 3, .6f));
    writes.clear();
    tick();
    weights(0, .7f);
    assert(request(handle(), 0, 3) == .6f && !view.expressions.enabled && view.preview.keys.empty());
    const auto chest = config.current(MHWI_BODY)->id.generation;
    assert(request(chest, 0, 0) == .8f && MHWI_SetEquipmentKey(chest, 0, 0, .1f));
    wearB();
    tick();
    assert(request(handle(), 0, 0) == .4f);
    wearA();
    tick();
    weights(0, .7f);
    assert(request(chest, 0, 0) == .1f && writes.size() == 6);
    const auto previous = config.snapshot()->target_id;
    put(fixture_manager + 0xae40, Address{0x910000});
    put(player + 0x12600, Address{0x910000});
    put(fixture_manager + 0x48, mhwi::equipment::Entry{0x910000, 1, -1, player});
    tick();
    assert(config.snapshot()->player_address == player && config.snapshot()->target_id != previous);
    weights(0, .7f);
    assert(writes.size() == 9 && config.unsaved().empty());
    reset();
    tick();
    weights(0, .7f);
    assert(writes.size() == 12 && readConfig(files, cfg::preferences).original == off);
    assert(config.unsaved().empty() && readConfig(files, gear).original == before);
    std::puts("PASS T01 hidden A-B-A, independent body, same address new target, recreated client, explicit zero and untouched aa");

    assert(MHWI_SetEquipmentKey(handle(), 1, 0, .51f));
    equipment_reader_ready = false;
    tick();
    assert(!config.snapshot());
    equipment_reader_ready = true;
    tick();
    weights(0, .51f);
    assert(writes.size() == 12);
    reset();
    view.preview.api.name = [](uint64_t h, uint32_t mesh, uint32_t key, char* name, uint32_t size) {
        return MHWI_EquipmentKeyName(h, mesh, mesh == 0 && key == 3 ? 2 : key, name, size);
    };
    writes.clear();
    tick(true);
    assert(writes.size() == 2 && view.weights[2]->waiting && !view.preview.keys[2].unique());
    assert(!config.current(MHWI_WAIST)->established.contains(wide0));
    std::puts("PASS T01/T04 failed snapshot pauses, recovered instance preserves external request, duplicate key locked");

    auto recheck = [&](cfg::Tick now) {
        morphgui::Manual manual{view.preview.api, view.expressions.session};
        config.apply(manual, now);
        view.refreshPreview();
    };
    reset();
    view.mesh = 0;
    view.preview.api.mesh = [](uint64_t h, uint32_t mesh, uint32_t* count) -> int {
        return mesh == 1 ? 0 : MHWI_EquipmentMesh(h, mesh, count);
    };
    tick(true);
    assert(view.counts[1] == UINT32_MAX && view.weights[2] && !view.weights[2]->waiting);
    assert(config.current(MHWI_WAIST)->uncertain.contains(1));
    view.mesh = panel::allMeshes;
    tick(true);
    assert(!view.preview.handle);
    reset();
    failMesh = 1;
    writes.clear();
    tick(true);
    assert(view.weights[2]->waiting && writes.size() == 2 && !view.configurationError.empty());
    const auto due = config.current(MHWI_WAIST)->retryAt;
    view.edit(2, .5f);
    tick(true);
    assert(config.unsaved().empty() && writes.size() == 2);
    view.mesh = 0;
    view.refreshPreview();
    showPage(view);
    assert(!view.weights[2]->waiting);
    view.edit(2, .15f);
    tick(true);
    assert(request(handle(), 0, 2) == .15f);
    failMesh = UINT32_MAX;
    recheck(due - 1);
    assert(writes.size() == 3);
    runtime_ready = false;
    recheck(due);
    assert(writes.size() == 4 && writes.back().result == MHWI_GROUP_REJECTED);
    runtime_ready = true;
    recheck(due + cfg::idleMs);
    recheck(due + 2 * cfg::idleMs);
    assert(writes.size() == 5 && writes.back().result == MHWI_GROUP_ACCEPTED);
    weights(.15f, .7f);
    assert(config.current(MHWI_WAIST)->warning.find("缺失") != std::string::npos);
    reset();
    rejectMesh = 1;
    tick(true);
    assert(view.weights[2]->waiting && !view.weights[1]->waiting);
    rejectMesh = UINT32_MAX;
    wearB();
    writes.clear();
    tick();
    recheck(cfg::never - 1);
    assert(writes.size() == 1 && writes.front().members.front().handle == handle());
    wearA();
    tick(true);
    std::puts("PASS T04 query/reject/retry scoped by mesh, locked merged row, independent edit, no repeat or late old-wear write");

    writes.clear();
    for (const float value : {-.1f, 1.1f, NAN, INFINITY}) view.edit(2, value);
    tick(true);
    assert(writes.empty() && config.unsaved().empty());
    view.preview.api.write = [](const MHWI_EquipmentWrite*, uint32_t count, uint32_t*) -> int {
        assert(count == 2);
        std::puts("batch result=STALE (forced after reservation), members=2");
        return MHWI_GROUP_STALE;
    };
    view.edit(2, .5f);
    tick(true);
    assert(config.snapshot() && config.unsaved().empty() && std::strstr(view.notice, "过期"));
    view.preview.api.write = writeBatch;
    tick(true);
    weights(0, .7f);
    reject = true;
    view.edit(2, .5f);
    tick(true);
    assert(config.unsaved().empty() && writes.size() == 1 && writes.back().members.size() == 2);
    weights(0, .7f);
    reject = false;
    view.edit(2, .25f);
    tick(true);
    const auto sent = config.unsaved().at(gear);
    std::printf("accepted version=%llu pending=%s\n", sent.version, sent.bytes.c_str());
    reject = true;
    view.edit(2, .3f, false, 1);
    view.edit(2, .4f, false, 1);
    assert(view.expressions.commands.size() == 1);
    tick(true);
    assert(writes.back().members.front().weight == .4f && writes.back().result == MHWI_GROUP_REJECTED);
    reject = false;
    const auto& retainedEdit = config.unsaved().at(gear);
    assert(sent.version == retainedEdit.version && sent.bytes == retainedEdit.bytes && readConfig(files, gear).original == before);
    std::printf("after rejection version=%llu pending=%s disk=%s\n", retainedEdit.version,
                retainedEdit.bytes.c_str(), before->c_str());
    auto expected = original;
    expected.manual[wide0] = expected.manual[wide1] = .25f;
    assert(config.current(MHWI_WAIST)->value.equipment == expected);
    weights(.25f, .25f);
    view.edit(2, .9f);
    view.mesh = 0;
    tick(true);
    assert(writes.size() == 3 && config.unsaved().at(gear).version == sent.version);
    view.mesh = panel::allMeshes;
    view.refreshPreview();
    view.edit(1, .11f);
    view.edit(3, .22f);
    view.edit(2, .5f);
    do { tick(true); } while (!view.expressions.commands.empty());
    weights(.5f, .5f);
    expected.manual[{0,"AA"}] = .11f;
    expected.manual[{0,"aa"}] = .22f;
    expected.manual[wide0] = expected.manual[wide1] = .5f;
    assert(request(handle(), 0, 1) == .11f && request(handle(), 0, 3) == .22f);
    assert(config.current(MHWI_WAIST)->value.equipment == expected);
    config.acknowledge(gear, sent.version, Error::Io, GetTickCount64());
    assert(config.unsaved().at(gear).write.error == Error::None);
    assert(config.unsaved().at(gear).write.due == cfg::never && readConfig(files, gear).original == before);
    config.saveAll();
    tick();
    assert(config.unsaved().empty() && readConfig(files, gear).equipment == expected);
    std::puts("PASS T02 exact AA/aa, merged members and JSON; T03 invalid, rejected first/replacement, changed selection; T07 latest version and explicit save");
    wearB();
    tick();
    wearA();
    tick(true);
    const auto path = (files.game / "nativePC" / gear.model).replace_extension(".json");
    assert(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_READONLY));
    view.edit(2, .6f, true);
    tick(true);
    config.saveAll();
    tick(true);
    assert(view.failedSave == gear && view.unsaved && config.unsaved().at(gear).write.error == Error::Io);
    assert(readConfig(files, gear).equipment == expected);
    wearB();
    tick();
    wearA();
    tick(true);
    weights(.5f, .5f);
    assert(!view.unsaved && !view.failedSave);
    view.edit(2, .6f, true);
    tick(true);
    assert(SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL));
    auto retry = [&] {
        view.saveAll();
        tick(true);
        tick(true);
    };
    retry();
    expected.manual[wide0] = expected.manual[wide1] = .6f;
    assert(!view.unsaved && readConfig(files, gear).equipment == expected);
    seed(files, gear, original);
    view.edit(2, .8f, true);
    tick(true);
    config.saveAll();
    tick(true);
    assert(view.failedSave == gear && config.unsaved().at(gear).write.error == Error::Conflict);
    retry();
    assert(readConfig(files, gear).equipment == original && view.unsaved);
    seed(files, gear, expected);
    retry();
    expected.manual[wide0] = expected.manual[wide1] = .8f;
    assert(readConfig(files, gear).equipment == expected && !view.unsaved);
    std::printf("after retry pending=%zu disk=%s\n", view.unsaved, readConfig(files, gear).original->c_str());
    std::puts("PASS T07 read-only, discard on rewear, explicit retry, conflict protected, bindings, hide and absent keys retained");

    // Only the two modified keys revert. Preserve another client's unrelated request.
    assert(MHWI_SetEquipmentKey(handle(), 0, 1, .91f));
    view.edit(2, .23f, true);
    tick(true);
    weights(.23f, .23f);
    writes.clear();
    view.hidden();
    rejectMesh = 1;
    tick();
    assert(!view.unsaved && writes.size() == 2);
    weights(.8f, .23f);
    rejectMesh = UINT32_MAX;
    recheck(config.current(gear.part)->retryAt);
    weights(.8f, .8f);
    assert(writes.size() == 3 && request(handle(), 0, 1) == .91f);
    assert(readConfig(files, gear).equipment == expected);
    std::puts("PASS Feat-001 hide rolls back to last save, retries rejected mesh and preserves unrelated weight");

    view.edit(2, .61f);
    view.saveAll();
    view.edit(2, .43f);
    view.hidden();
    do { tick(true); } while (view.discardQueued);
    weights(.61f, .61f);
    expected.manual[wide0] = expected.manual[wide1] = .61f;
    assert(!view.unsaved && readConfig(files, gear).equipment == expected);
    std::puts("PASS Feat-001 forced hide respects queued Save, later edits roll back");
    auto full = original;
    while (full.manual.size() + full.bindings.size() < cfg::maxEntries)
        full.manual[{9, std::to_string(full.manual.size())}] = 0;
    seed(files, gear, full);
    reset();
    tick(true);
    writes.clear();
    const auto aa = request(handle(), 0, 1);
    view.edit(1, .8f, false, 1);
    view.edit(1, .9f, false, 1);
    assert(view.expressions.commands.size() == 1);
    tick(true);
    assert(writes.empty() && !view.unsaved && request(handle(), 0, 1) == aa);
    view.binding(config.current(gear.part)->id, wide1, m::Rule::BlinkRight, true);
    tick(true);
    assert(view.expressions.error == Error::Limit && !view.unsaved && writes.empty());
    assert(readConfig(files, gear).equipment == full && config.current(MHWI_WAIST)->value.equipment == full);
    std::puts("PASS T03 8193rd entry zero calls with disk and requests unchanged");

    seed(files, gear, original);
    reset();
    tick(true);
    writes.clear();
    auto& queue = view.expressions.commands;
    auto slide = [&](float value) { view.edit(2, value, false, 1); };
    auto drain = [&] { while (!queue.empty()) tick(true); };
    slide(.1f);
    slide(.2f);
    slide(NAN);
    assert(queue.size() == 1);
    // Simulate new input arriving while the first edit is already off the queue.
    auto running = std::move(queue.front());
    queue.pop_front();
    slide(.3f);
    slide(.4f);
    {
        morphgui::Expressions::Lock lock(gui);
        running(lock);
    }
    weights(.2f, .2f);
    assert(queue.size() == 1);
    view.edit(1, .5f, false, 1);
    slide(.6f);
    view.edit(2, .7f, true);
    slide(.8f);
    view.expressions.post([&] { weights(.8f, .8f); });
    slide(.9f);
    view.edit(2, .95f, false, 2);
    view.saveAll();
    assert(queue.size() == 9);
    drain();
    const float sequence[]{.2f, .4f, .5f, .6f, .7f, .8f, .9f, .95f};
    assert(writes.size() == std::size(sequence));
    for (size_t i = 0; i < writes.size(); ++i) {
        assert(writes[i].result == MHWI_GROUP_ACCEPTED && writes[i].members.size() == (i == 2 ? 1u : 2u));
        for (const auto& member : writes[i].members) assert(member.weight == sequence[i]);
    }
    tick(true);
    assert(!view.unsaved && readConfig(files, gear).equipment.manual.at(wide1) == .95f);
    std::puts("PASS T08 tail only, in-flight preserved, A-B-A, numeric, queued event, distinct gestures and save in FIFO order");

    // A target or membership change must never replace a previous selection.
    writes.clear();
    slide(.12f);
    ++view.wear;
    slide(.13f);
    --view.wear;
    slide(.14f);
    std::swap(view.preview.keys[2].members[0], view.preview.keys[2].members[1]);
    slide(.15f);
    std::swap(view.preview.keys[2].members[0], view.preview.keys[2].members[1]);
    slide(.16f);
    assert(queue.size() == 5);
    drain();
    assert(writes.size() == 3 && writes[0].members[0].weight == .12f &&
           writes[1].members[0].weight == .14f && writes[2].members[0].weight == .16f);
    weights(.16f, .16f);
    slide(.17f);
    slide(.18f);
    wearB();
    drain();
    assert(writes.size() == 4 && writes.back().members.front().handle == handle());
    assert(request(handle(), 0, 0) == .4f);
    assert(readConfig(files, gear).equipment.manual.at(wide0) == .95f);
    config.saveAll();
    tick();
    assert(!view.unsaved && readConfig(files, gear).equipment.manual.at(wide0) == .95f);
    std::puts("PASS T08 wear and complete member boundaries, merged stale edit rejected after swap");

    // Use the real ImGui controls with the worker deliberately one frame behind.
    using Close = morphgui::View::Close;
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1000, 700};
    unsigned char* pixels{};
    int width{}, height{};
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    float panelWidth = 600;
    ImGuiTabBar* tabs{};
    ImVec2 savePoint;
    auto frame = [&](bool requestClose = false, bool escape = false) {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({panelWidth, 600});
        ImGui::Begin("manual save");
        ImGui::BeginDisabled(view.close != Close::Idle);
        view.draw();
        ImGui::EndDisabled();
        tabs = GImGui->TabBars.GetByKey(ImGui::GetID("panel-tabs"));
        savePoint = {ImGui::GetCurrentWindow()->WorkRect.Max.x - 12,
                     tabs->BarRect.Max.y + ImGui::GetStyle().ItemSpacing.y + 8};
        const bool hide = view.closeDialog(requestClose, escape);
        ImGui::End();
        ImGui::Render();
        return hide;
    };
    auto press = [&](const char* label) {
        assert(!frame());
        auto* window = ImGui::FindWindowByName("关闭面板");
        assert(window && window->WasActive);
        ImGui::ActivateItemByID(window->GetID(label));
        return frame();
    };
    assert(frame(true));
    view.close = Close::Idle;
    view.hideFaceHair(config.current(other.part)->id, true);
    assert(!frame(false, true) && view.close == Close::Requested);
    tick();
    assert(!frame() && view.close == Close::Confirm && view.unsaved == 1);
    assert(!frame(false, true) && view.close == Close::Idle);
    assert(!frame(true) && !press("取消") && view.close == Close::Idle);
    assert(!frame(true) && !press("放弃修改并关闭") && view.close == Close::Discarding);
    tick();
    assert(frame() && view.close == Close::Sent && !view.unsaved);
    assert(!config.current(other.part)->value.equipment.hideFaceHair && !readConfig(files, other).equipment.hideFaceHair);
    view.hideFaceHair(config.current(other.part)->id, true);
    view.close = Close::Idle;
    tick();
    assert(view.unsaved && !readConfig(files, other).equipment.hideFaceHair);
    // The right edge of the first row below each tab must hit Save, even at minimum width.
    for (const float widthPx : {360.f, 700.f}) {
        panelWidth = widthPx;
        for (int tab : {1, 2, 0}) {
            tabs->NextSelectedTabId = tabs->Tabs[tab].ID;
            assert(!frame() && tabs->SelectedTabId == tabs->Tabs[tab].ID);
            io.AddMousePosEvent(savePoint.x, savePoint.y);
            assert(!frame());
            io.AddMouseButtonEvent(0, true);
            assert(!frame() && ImGui::GetActiveID());
            io.AddMouseButtonEvent(0, false);
            assert(!frame() && view.save == morphgui::View::Save::Queued);
            if (tab || widthPx != 700.f) {
                drain();
                tick();
                assert(!view.unsaved);
                view.hideFaceHair(config.current(other.part)->id, !readConfig(files, other).equipment.hideFaceHair);
                tick();
                assert(view.unsaved == 1);
            }
        }
    }
    std::puts("PASS Feat-001 right-aligned save on three tabs at 360 and 700 px");
    view.hideFaceHair(config.current(other.part)->id, true);
    drain();
    tick();
    assert(view.unsaved == 1 && !readConfig(files, other).equipment.hideFaceHair);
    const auto otherPath = (files.game / "nativePC" / other.model).replace_extension(".json");
    assert(SetFileAttributesW(otherPath.c_str(), FILE_ATTRIBUTE_READONLY));
    assert(!frame(true) && !press("保存并关闭"));
    tick();
    assert(!frame() && view.close == Close::Saving);
    tick();
    assert(!frame() && view.close == Close::Confirm && view.failedSave == other);
    assert(view.unsaved && view.configurationError.find(cfg::message(Error::Io)) != std::string::npos);
    assert(SetFileAttributesW(otherPath.c_str(), FILE_ATTRIBUTE_NORMAL));
    assert(!press("保存并关闭"));
    tick();
    tick();
    assert(frame() && !view.unsaved && readConfig(files, other).equipment.hideFaceHair);
    ImGui::DestroyContext();
    std::puts("PASS Feat-001 ImGui save, queued edit, clean close, Esc cancel, discard, failure and save before close");
}

#include "automatic.hpp"
#include "visibility.hpp"
#include "camera.hpp"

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
    int step = 0;
    for (bool narrow : {false, true, false}) {
        for (int frame = 0; frame < 9; ++frame, ++step) {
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
            // Focus the second row before scrolling so the clipper has two disjoint ranges.
            auto& io = ImGui::GetIO();
            if (step == 1) io.AddMousePosEvent(child->InnerRect.Max.x - 35,
                child->InnerRect.Min.y + 2.5f * (ImGui::GetFrameHeight() + 2 * ImGui::GetStyle().CellPadding.y));
            if (step == 2 || step == 3) io.AddMouseButtonEvent(0, step == 2);
            if (step >= 4) ImGui::SetScrollY(child, child->ScrollMax.y);
            if (frame == 8) {
                assert(child->Scroll.y == child->ScrollMax.y && view.visible.back() == view.filtered.back());
                assert(view.visible.size() < 25);
                if (step == 8) assert(view.visible.front() == 1 && view.visible[1] > 70);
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
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    checkInstallRetries();
    camera_test::check();
    _set_error_mode(_OUT_TO_STDERR);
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
    panel::config::Files files{dir};
    auto& config = view.configuration;
    std::recursive_mutex gui;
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
    auto tick = [&](bool available = true) {
        config.flush(files, GetTickCount64(), view.discardQueued);
        config.discover(files, GetTickCount64(), view.preview.api.snapshot, [](const auto&) {});
        morphgui::Expressions::Lock lock(gui);
        view.refresh = true;
        return view.update(lock, source, sample, available);
    };
    state.enumerate = true;
    assert(!tick());
    assert(view.mesh == panel::allMeshes && view.preview.keys.size() == 5);
    assert(view.preview.keys[2].name == "加宽" && view.preview.keys[2].members.size() == 2);
    using Clock = morphgui::View::Clock;
    using namespace std::chrono_literals;
    static unsigned reads;
    view.preview.api.weight = [](uint64_t h, unsigned mesh, unsigned key, float* out) {
        ++reads;
        return MHWI_GetEquipmentKeyWeight(h, mesh, key, out);
    };
    const auto start = Clock::now();
    assert(view.visible.empty() && !view.weights[2]);
    view.visible = {0, 4};
    view.readVisible(start);
    assert(reads == 2 && !view.weights[2]);
    view.visible = {0, 2, 4};
    view.readVisible(start + 1ms);
    assert(reads == 4);
    view.readVisible(start + 999ms);
    assert(reads == 4);
    view.readVisible(start + 1s);
    assert(reads == 6);
    view.hidePreview();
    view.readVisible(start + 3s);
    assert(reads == 6 && !view.weights[2]);
    view.onlyNonzero = true;
    view.refreshPreview();
    assert(view.filtered.empty() && reads == 6); // External .8 is not manual configuration.
    view.onlyNonzero = false;
    view.filterKeys();
    showPage(view);
    assert(reads == 12);
    std::puts("PASS sparse display readback, newly visible members, 1 Hz static refresh and reopen");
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
    reads = 0;
    view.edit(view.filtered.front(), .8f);
    assert(!tick() && lastWriteCount == 2);
    view.refreshPreview();
    assert(reads == 4); // Two first-edit originals and two post-write readbacks.
    assert(!view.weights[2]->mixed && view.weights[2]->value == .8f);
    view.edit(2, .35f);
    assert(!tick());
    view.discard();
    assert(!tick() && !view.unsaved && config.current(gear.part)->value.equipment.manual.empty());
    assert(request(waist.generation, 0, 2) == 0 && request(waist.generation, 1, 1) == .8f);
    assert(!readConfig(files, gear).original);
    view.edit(2, .8f);
    assert(!tick());
    std::puts("PASS Feat-001 absent JSON restores distinct original weights on both merged members");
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
    auto bind = [&](const m::Target& target, m::Rule rule, bool select = true) {
        view.binding(config.current(target.part)->id, {target.mesh, target.name}, rule, select);
    };
    bind(lid, m::Rule::BlinkLeft);
    bind(mouth, m::Rule::LipOpen);
    assert(tick() && source.calls == 1 && !session.HasControl());
    state.measure = true;
    ++source.sequence;
    assert(tick() && session.Controls(view.wear, lid) && session.Controls(view.wear, mouth));
    assert(session.Last().sequence == 1 && state.counters.samples == 1 && state.counters.batches == 1);
    const auto& signals = session.Last().signals;
    assert(session.Entries()[1].mapped.weight == signals.lipOpen.value);
    const float driven = float(signals.blinkLeft.value);
    view.edit(1, .9f);
    view.edit(0, .3f);
    assert(tick() && state.counters.samples == 1 && state.counters.batches == 1);
    assert(view.preview.read(1, weight) && weight == driven);
    assert(view.preview.read(0, weight) && weight == .3f);
    view.mesh = panel::allMeshes;
    view.refreshPreview();
    assert(view.controlled(2));
    view.onlyNonzero = true;
    reads = 0;
    view.refreshPreview();
    assert((view.filtered == std::vector<uint32_t>{4,0,2}) && reads == 0);
    strcpy_s(view.search, "宽");
    view.filterKeys();
    assert(view.filtered == std::vector<uint32_t>{2});
    view.search[0] = '\0';
    view.onlyNonzero = false;
    view.filterKeys();
    assert((view.filtered == std::vector<uint32_t>{0,1,2,3,4}));
    std::puts("PASS filter manual rows, merged control precedence, search, original order and no weight reads");
    const auto controlledStart = Clock::now();
    view.visible = {2};
    reads = 0;
    view.readVisible(controlledStart);
    assert(reads == 2);
    for (int ms = 1; ms < 1000; ++ms)
        view.readVisible(controlledStart + std::chrono::milliseconds(ms));
    assert(reads == 61); // 60 driven samples and one static sibling.
    view.readVisible(controlledStart + 1s);
    assert(reads == 63);
    std::puts("PASS merged row samples only its controlled member at 60 Hz");
    view.edit(2, .7f, false, 5);
    view.edit(2, .9f, false, 5);
    assert(state.commands.size() == 1);
    assert(tick() && std::strstr(view.notice, "自动控制"));
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 0, 2, &weight) && weight == .8f);
    view.mesh = 1;
    view.refreshPreview();
    showPage(view);
    std::puts("PASS direct binding, multi-target mapping, duplicate pose, manual lock and independent key");
    view.automatic(false);
    reject = true;
    assert(tick() && session.Entries()[0].restoring && session.Entries()[0].writeFailed);
    view.onlyNonzero = true;
    view.refreshPreview();
    assert((view.filtered == std::vector<uint32_t>{0,1}) && view.controlled(1));
    view.onlyNonzero = false;
    view.filterKeys();
    reject = false;
    view.edit(1, .1f);
    assert(!tick() && !session.HasControl());
    assert(std::strstr(view.notice, "待恢复"));
    assert(view.weights[1]->value == .8f && !view.weights[1]->members[0].controlled);
    assert(view.preview.read(1, weight) && weight == .8f);
    view.edit(1, .4f);
    assert(!tick() && view.preview.read(1, weight) && weight == .4f);
    view.automatic(true);
    ++source.sequence;
    assert(tick() && session.HasControl());
    assert(!tick(false) && view.preview.read(1, weight) && weight == .4f);
    assert(config.automatic());
    view.automatic(false);
    std::puts("PASS failed restore retains lock after disable, retry, manual edit and controlled stop");
    view.edit(1, .8f);
    assert(!tick());
    view.mesh = panel::allMeshes;
    view.refreshPreview();
    showPage(view);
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
    view.readVisible(Clock::now() + 1s);
    view.notice = "";
    auto equipmentPage = [&](bool consume = true) {
        view.refreshPreview();
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(850, 600));
        ImGui::Begin("equipment");
        const auto origin = ImGui::GetCursorScreenPos();
        view.equipment();
        ImGui::End();
        ImGui::Render();
        if (consume) assert(!tick());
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
    // Clicking the first member's value still edits the other members.
    assert(MHWI_SetEquipmentKey(waist.generation, 1, 0, 0));
    view.readVisible(Clock::now() + 1s);
    equipmentPage();
    assert(view.weights[2]->mixed);
    io.AddMouseButtonEvent(0, true);
    equipmentPage(false);
    const auto sliderId = ImGui::GetActiveID();
    io.AddMouseButtonEvent(0, false);
    equipmentPage(false);
    assert(state.commands.size() == 1);
    do { assert(!tick()); } while (!state.commands.empty());
    assert(!view.weights[2]->mixed && !tick());

    // Two discrete keyboard steps on the same active slider must execute in order.
    const auto startWeight = view.weights[2]->value;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    auto press = [&](ImGuiKey key) {
        io.AddKeyEvent(key, true);
        equipmentPage(false);
        io.AddKeyEvent(key, false);
        equipmentPage(false);
    };
    writes.clear();
    ImGui::ActivateItemByID(sliderId);
    equipmentPage(false);
    assert(ImGui::GetActiveID() == sliderId);
    press(ImGuiKey_RightArrow);
    press(ImGuiKey_RightArrow);
    assert(state.commands.size() == 2);
    press(ImGuiKey_Escape); // ImGui restores the value from activation.
    io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
    do { assert(!tick()); } while (!state.commands.empty());
    assert(!tick() && writes.size() == 3 && view.unsaved);
    assert(writes[0].members.front().weight < writes[1].members.front().weight);
    assert(writes[2].members.front().weight == startWeight && view.weights[2]->value == startWeight);
    std::puts("PASS T08 mixed click, keyboard steps and widget cancellation stay discrete");
    // Delay worker consumption across two real ImGui gestures on the same row.
    writes.clear();
    for (int gesture = 0; gesture < 2; ++gesture) {
        io.AddMousePosEvent(equipmentOrigin.x + 500, rowY);
        equipmentPage(false);
        io.AddMouseButtonEvent(0, true);
        equipmentPage(false);
        for (float x : {520.f, 580.f, 610.f + gesture * 20.f}) {
            io.AddMousePosEvent(equipmentOrigin.x + x, rowY);
            equipmentPage(false);
        }
        assert(state.commands.size() == size_t(gesture + 1));
        io.AddMouseButtonEvent(0, false);
        equipmentPage(false);
        assert(state.commands.size() == size_t(gesture + 1));
    }
    do { assert(!tick()); } while (!state.commands.empty());
    assert(!tick() && view.unsaved);
    config.saveAll();
    assert(!tick() && writes.size() == 2 && !view.unsaved);
    const auto lastDrag = writes.back().members.front().weight;
    assert(writes[0].members.size() == 2 && writes[1].members.size() == 2);
    assert(writes[0].members.front().weight < lastDrag && view.weights[2]->value == lastDrag);
    assert(readConfig(files, gear).equipment.manual.at(wide0) == lastDrag);
    std::puts("PASS T08 two real slider gestures, one pending edit per gesture");
    const auto checkX = 850 - 2*ImGui::GetStyle().WindowPadding.x - ImGui::GetFontSize()*20 -
        ImGui::GetStyle().ItemSpacing.x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemInnerSpacing.x -
        ImGui::CalcTextSize("只显示非0").x + 6;
    clickEquipment(checkX, searchY + 6);
    assert(view.onlyNonzero && view.filtered == std::vector<uint32_t>{2});
    equipmentPage();
    io.AddMousePosEvent(equipmentOrigin.x + 500, rowY);
    equipmentPage();
    io.AddMouseButtonEvent(0,true);
    equipmentPage();
    io.AddMousePosEvent(equipmentOrigin.x + 300, rowY);
    equipmentPage();
    assert(view.weights[2]->value == 0 && view.editing == 2u && view.filtered.size() == 1);
    equipmentPage();
    assert(view.filtered.size() == 1);
    io.AddMouseButtonEvent(0,false);
    equipmentPage();
    assert(!view.editing && view.filtered.empty());
    view.edit(2, lastDrag, true);
    equipmentPage();
    equipmentPage();
    equipmentPage();
    assert(view.filtered.size() == 1 && view.weights[2]->value == lastDrag);
    std::puts("PASS filter keeps zero during drag and removes on release");
    assert(MHWI_SetEquipmentKey(waist.generation, 0, 2, 0));
    view.readVisible(Clock::now() + 1s);
    clickEquipment(800, rowY);
    io.AddInputCharactersUTF8("0");
    equipmentPage();
    assert(view.weights[2]->mixed);
    io.AddKeyEvent(ImGuiKey_Enter, true);
    equipmentPage();
    io.AddKeyEvent(ImGuiKey_Enter, false);
    equipmentPage();
    assert(!view.weights[2]->mixed && view.weights[2]->value == 0);
    assert(view.filtered.empty());
    clickEquipment(checkX, searchY + 6);
    assert(!view.onlyNonzero && view.filtered == std::vector<uint32_t>{2});
    equipmentPage();
    std::puts("PASS filter numeric zero and checkbox restore with search");
    assert(view.unsaved && readConfig(files, gear).equipment.manual.at(wide0) == lastDrag);
    config.saveAll();
    assert(!tick());
    auto merged = readConfig(files, gear).equipment;
    assert(merged.manual.at(wide0) == 0 && merged.manual.at(wide1) == 0);
    // Returning to the last readback must replace the pending middle value.
    writes.clear();
    io.AddMousePosEvent(equipmentOrigin.x + 600, rowY);
    equipmentPage(false);
    io.AddMouseButtonEvent(0, true);
    equipmentPage(false);
    assert(state.commands.size() == 1);
    io.AddMousePosEvent(equipmentOrigin.x + 300, rowY);
    equipmentPage(false);
    io.AddMouseButtonEvent(0, false);
    equipmentPage(false);
    assert(state.commands.size() == 1);
    do { assert(!tick()); } while (!state.commands.empty());
    config.saveAll();
    assert(!tick() && !view.unsaved && writes.size() == 1 && writes[0].members.size() == 2);
    assert(!view.weights[2]->mixed && view.weights[2]->value == 0);
    assert(readConfig(files, gear).equipment == merged);
    std::puts("PASS T08 drag back to zero before worker consumption, one batch and matching disk");
    view.mesh = 1;
    equipmentPage();
    clickEquipment(540, rowY);
    assert(lastWriteCount == 1 && view.weights[0]->value > 0 && request(waist.generation, 0, 2) == 0);
    equipmentPage();
    assert(view.unsaved && readConfig(files, gear).equipment == merged);
    config.saveAll();
    assert(!tick());
    assert(readConfig(files, gear).equipment.manual.at(wide1) == view.weights[0]->value);
    clickEquipment(800, rowY);
    io.AddInputCharactersUTF8("0");
    equipmentPage();
    io.AddKeyEvent(ImGuiKey_Enter, true);
    equipmentPage();
    io.AddKeyEvent(ImGuiKey_Enter, false);
    equipmentPage();
    config.saveAll();
    assert(!tick() && view.weights[0]->value == 0 && readConfig(files, gear).equipment == merged);
    view.mesh = panel::allMeshes;
    view.refreshPreview();
    std::puts("PASS T02 ImGui search, slider and numeric input on merged and single rows, per-member readback and disk");
    // Reload all loaded blocks even when the search only shows one merged row.
    static std::vector<std::pair<uint64_t,uint32_t>> reloads;
    view.preview.api.reload = [](uint64_t handle, uint32_t ordinal) {
        reloads.emplace_back(handle, ordinal);
        return MHWI_ReloadEquipmentPreviewChecked(handle, ordinal);
    };
    const auto beforeReload = waist.generation;
    clickEquipment(25, searchY + 6);
    assert(reloads.size() == 2 && reloads[0].first == beforeReload && reloads[0].second == 0);
    assert(reloads[1].first != beforeReload && reloads[1].second == 1);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist) && waist.generation != reloads[1].first);
    assert(view.mesh == panel::allMeshes && view.preview.handle == waist.generation);
    assert(std::strstr(view.notice, "重载成功") && view.filtered == std::vector<uint32_t>{2});
    view.preview.api.reload = [](uint64_t handle, uint32_t ordinal) -> int {
        if (ordinal == 0) return MHWI_PREVIEW_RETAINED_INVALID;
        return MHWI_ReloadEquipmentPreviewChecked(handle, ordinal);
    };
    view.reload();
    assert(!tick() && std::strstr(view.notice, "部分子网格"));
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist) && view.preview.handle == waist.generation);
    view.preview.api.reload = preview.api.reload;
    view.notice = "";
    std::puts("PASS reload all from merged UI, fresh handle per block, search preserved and partial failure reported");
    // Exercise the real widgets with ImGui input and the worker command queue.
    state.enumerate = true;
    assert(!tick());
    auto pickerRule = m::Rule::BlinkRight;
    float retryOffset{};
    auto page = [&](bool picker, const char* transcript = nullptr) {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(ImVec2(850, 600));
        ImGui::Begin("expressions");
        const auto origin = ImGui::GetCursorScreenPos();
        retryOffset = ImGui::GetFrameHeightWithSpacing() + ImGui::GetTextLineHeightWithSpacing();
        if (transcript) ImGui::LogToFile(-1, transcript);
        if (picker) morphgui::expressionCombo(view, pickerRule);
        else morphgui::expressionPage(view);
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
    for (auto rule : {m::Rule::BlinkLeft, m::Rule::LipOpen}) {
        pickerRule = rule;
        click(true);
        page(true);
        io.AddInputCharactersUTF8("AA");
        page(true);
        click(true, firstKey);
        assert(config.current(gear.part)->value.equipment.bindings.at({0, "AA"}) == rule);
        click(true, firstKey);
        assert(session.Entries().size() == 2);
        closePicker();
    }
    pickerRule = m::Rule::BlinkRight;
    click(true);
    page(true);
    io.AddInputCharactersUTF8("眉");
    page(true);
    click(true, firstKey);
    assert(config.current(gear.part)->value.equipment.bindings.at({0, "眉"}) == m::Rule::LipOpen);
    closePicker();
    std::puts("PASS PR004 T06 real picker three rules, occupied target disabled");

    const auto oldWear = MHWI_EquipmentWear(waist.generation);
    assert(MHWI_SetEquipmentKey(waist.generation, 1, 0, .65f));
    view.automatic(true);
    ++source.sequence;
    assert(tick() && session.Controls(oldWear, lid));
    fixture("2\n\"收紧\" all -1 0 0\nend\n\"加宽\" all 6 0 0\nend\n");
    assert(MHWI_ReloadEquipmentPreviewChecked(waist.generation, 1) == MHWI_PREVIEW_LOADED);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist) && MHWI_EquipmentWear(waist.generation) == oldWear);
    ++source.sequence;
    assert(tick() && session.Controls(oldWear, lid));
    view.automatic(false);
    assert(!tick() && MHWI_GetEquipmentKeyWeight(waist.generation, 1, 1, &weight) && weight == .65f);
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 0, &weight) && weight == .3f);
    std::puts("PASS same-wear reload restores the original by name after key reorder");

    view.automatic(true);
    ++source.sequence;
    assert(tick() && session.Controls(oldWear, lid));
    view.refreshPreview();
    config.saveAll();
    const auto otherModel = "pl/f_equip/pl001_0000/wst/mod/f_wst001_0000.mod3";
    equip(0x650000, otherModel, {1}, MHWI_WAIST);
    view.edit(0, .2f);
    const auto calls = source.calls;
    assert(!tick() && session.Entries().empty() && source.calls == calls);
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
    assert(tick() && !session.HasControl());
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 1, &weight) && weight == 0);
    assert(MHWI_SetEquipmentKey(waist.generation, 1, 1, .55f));
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 1, &weight) && weight == .55f);
    ++source.sequence;
    assert(tick() && session.Controls(newWear, lid) && session.Controls(newWear, mouth));
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 1, &weight) && weight == driven);
    view.mesh = 1;
    view.refreshPreview();
    showPage(view);
    assert(view.weights[1]->value == driven);
    bind(lid, m::Rule::BlinkLeft, false);
    assert(tick() && !session.Controls(newWear, lid) && session.Controls(newWear, mouth));
    assert(view.weights[1]->value == .55f);
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 1, &weight) && weight == .55f);
    std::puts("PASS unbound model stays idle, returning model takes control and restores only its own weight");

    // Unequipped bindings disappear from the picker and return with their model.
    const m::Target retained{MHWI_WAIST, 1, model, "收紧"};
    bind(retained, m::Rule::BlinkRight);
    bind(rightLid, m::Rule::BlinkRight);
    ++source.sequence;
    assert(tick() && session.Controls(newWear, rightLid) && session.Controls(newWear, retained));
    config.saveAll();
    equip(0x850000, otherModel, {1}, MHWI_WAIST);
    assert(!tick() && session.Entries().empty());
    click(true);
    page(true);
    assert(state.slots[MHWI_WAIST].meshes.at(0).empty() && session.Entries().empty());
    io.AddInputCharactersUTF8("AA");
    page(true);
    click(true, firstKey);
    assert(session.Entries().empty() && !session.HasControl());
    closePicker();
    equip(0x950000, model, {1, 0, 0, 0, 0, 0, 1}, MHWI_WAIST);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist));
    const auto returned = MHWI_EquipmentWear(waist.generation);
    ++source.sequence;
    assert(tick() && session.Controls(returned, retained) && session.Controls(returned, mouth));
    assert(session.Controls(returned, rightLid));
    bind(rightLid, m::Rule::BlinkRight, false);
    assert(tick() && !session.Controls(returned, rightLid));
    std::puts("PASS unloaded model absent from picker, three bindings restored on return");

    fixture("1\n\"加宽\" all 6 0 0\nend\n");
    assert(MHWI_ReloadEquipmentPreviewChecked(waist.generation, 1) == MHWI_PREVIEW_LOADED);
    assert(tick() && view.wear == returned && !session.Controls(returned, retained));
    assert(session.Controls(returned, mouth));
    std::printf("release=key-removed wear=%llu mesh=1 retained mouth control\n", returned);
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
    // Refresh the configuration while Session owns a request.
    const cfg::Key brow{0, "眉"};
    cfg::Equipment saved{{{brow, .42f}, {wide1, .35f}, {tight, .3f}}};
    saved.bindings[brow] = m::Rule::LipOpen;
    seed(files, gear, saved);
    config = {};
    writes.clear();
    rejectMesh = 0;
    assert(tick() && session.Controls(returned, mouth));
    assert(writes.size() == 2 && writes[0].members.size() == 1 && writes[0].members[0].mesh == 1);
    assert(writes[1].result == MHWI_GROUP_REJECTED && writes[1].members[0].weight == 0);
    rejectMesh = UINT32_MAX;
    auto retryManual = [&] {
        const auto due = config.current(MHWI_WAIST)->retryAt;
        assert(due != cfg::never);
        morphgui::Manual manual{view.preview.api, state.session};
        config.apply(manual, due);
    };
    view.automatic(false);
    reject = true;
    assert(tick() && session.Controls(returned, mouth));
    writes.clear();
    retryManual();
    assert(writes.empty() && session.Entries()[0].restoring);
    reject = false;
    assert(!tick() && !session.HasControl());
    assert(request(view.preview.handle, 0, 0) == 0);
    retryManual();
    assert(request(view.preview.handle, 0, 0) == .42f && config.unsaved().empty());
    view.mesh = 1;
    view.refreshPreview();
    showPage(view);
    assert(MHWI_SetEquipmentKey(view.preview.handle, 1, 0, .61f));
    view.readVisible(Clock::now() + 1s);
    assert(!tick() && view.weights[0]->value == .61f);
    const auto oldHandle = view.preview.handle;
    fixture("2\n\"收紧\" all -1 0 0\nend\n\"加宽\" all 6 0 0\nend\n");
    view.edit(0, .99f);
    assert(MHWI_ReloadEquipmentPreviewChecked(oldHandle, 1) == MHWI_PREVIEW_LOADED);
    view.preview.api.status = queryStatus;
    failMesh = 1;
    writes.clear();
    assert(!tick() && view.visible.empty() && !view.weights[1] && writes.empty());
    showPage(view);
    assert(view.weights[1]->waiting);
    assert(view.preview.handle != oldHandle && request(view.preview.handle, 1, 1) == .61f);
    failMesh = UINT32_MAX;
    retryManual();
    assert(writes.size() == 1 && writes.front().members.size() == 1 && writes.front().members.front().key == 0);
    assert(request(view.preview.handle, 1, 1) == .61f && request(view.preview.handle, 1, 0) == .3f);
    assert(!tick() && view.weights[1]->value == .61f && !view.weights[1]->waiting);
    const auto retainedHandle = view.preview.handle;
    std::ofstream(file) << "invalid";
    view.reload();
    assert(!tick() && view.preview.handle == retainedHandle && std::strstr(view.notice, "仍在预览"));
    view.preview.api.reload = [](uint64_t, uint32_t) -> int { return MHWI_PREVIEW_REJECTED; };
    view.reload();
    assert(!tick() && config.snapshot() && std::strstr(view.notice, "拒绝"));
    view.preview.api.reload = preview.api.reload;
    assert(!tick() && view.preview.handle == retainedHandle && writes.size() == 1);
    assert(config.unsaved().empty() && readConfig(files, gear).equipment == saved);
    view.edit(0, .27f, true);
    assert(!tick() && view.unsaved);
    config.saveAll();
    assert(!tick());
    saved.manual[tight] = .27f;
    assert(request(view.preview.handle, 1, 1) == .61f && request(view.preview.handle, 1, 0) == .27f);
    assert(readConfig(files, gear).equipment == saved && !view.unsaved);
    std::printf("external=0.61 after edit pending=%zu disk=%s\n", view.unsaved, readConfig(files, gear).original->c_str());
    fixture("1\n\"加宽\" all 6 0 0\nend\n");
    view.edit(0, .27f, false, 6);
    view.reload();
    view.edit(0, .87f, false, 6);
    view.edit(0, .88f, false, 6);
    assert(state.commands.size() == 3);
    do { assert(!tick()); } while (!state.commands.empty());
    config.saveAll();
    assert(!tick() && !view.unsaved);
    assert(view.preview.keys.size() == 1 && request(view.preview.handle, 1, 0) == .61f);
    assert(readConfig(files, gear).equipment == saved);
    std::puts("PASS T05/T06 controlled and restoring deferred, migrated 0.61 survives failed query, only missing key reapplied, retained/rejected/local reload and stale edit, JSON isolated");
    checkManual(dir / "manual", preview.api);
    checkAutomatic(dir / "automatic", preview.api, sample, fixture);
    visibility_test::check(dir / "visibility", preview.api, sample);
}
