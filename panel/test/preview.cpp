// Run the panel against the same equipment API implementation as the offline host.
#include "../../runtime/test/equipment_api_host.h"
#include "../View.hpp"

namespace {
std::vector<MHWI_EquipmentWrite> acceptedWrites;
uint64_t rejectHandle{}, incompleteHandle{};
uint32_t rejectMesh{};
unsigned reads{};
const char* reEquipModel{};

int write_weights(const MHWI_EquipmentWrite* writes, uint32_t count, uint32_t* failedPart) {
    if (reEquipModel) {
        equip(0x560000, reEquipModel, {1, 0, 0, 0, 0, 0, 1}, MHWI_WAIST);
        reEquipModel = nullptr;
    }
    for (uint32_t i = 0; i < count; ++i) {
        if (writes[i].handle == rejectHandle && writes[i].mesh == rejectMesh) {
            if (failedPart) *failedPart = MHWI_WAIST;
            return MHWI_GROUP_REJECTED;
        }
    }
    const int result = MHWI_SetEquipmentKeys(writes, count, failedPart);
    if (result == MHWI_GROUP_ACCEPTED) acceptedWrites.assign(writes, writes + count);
    return result;
}

int read_weight(uint64_t handle, uint32_t mesh, uint32_t key, float* weight) {
    ++reads;
    return MHWI_GetEquipmentKeyWeight(handle, mesh, key, weight);
}

int read_mesh(uint64_t handle, uint32_t mesh, uint32_t* count) {
    return handle != incompleteHandle && MHWI_EquipmentMesh(handle, mesh, count);
}

void expect_weight(uint64_t handle, uint32_t mesh, uint32_t key, float expected) {
    float value{};
    assert(MHWI_GetEquipmentKeyWeight(handle, mesh, key, &value) && value == expected);
}
}


int wmain(int argc, wchar_t** argv) {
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
        "1\n\"眉\" all 0 1 0\nend\n";
    auto fixture = [&](const std::string& keys) { write_fixture(file, {{0, first}, {1, header + keys}}); };
    fixture("1\n\"加宽\" all 2 0 0\nend\n");
    const char* bodyModel = "pl/f_equip/pl024_0000/body/mod/f_body024_0000.mod3";
    const auto bodyFile = std::filesystem::path(installed_equipment.native / bodyModel).replace_extension(".mhwishape");
    std::filesystem::create_directories(bodyFile.parent_path());
    write_fixture(bodyFile, {{0, "0 0 0 0 0 0 0 720 3744 385888 104880 32 "
        "7a21ac0d7bbe4c1ef6cbb558bfe4c893cd83f41ad90e7c3188e5ab1618fb5b89 "
        "5f4b461dfd0c19476253de54d601a9c6ed4dfe60e869d5805a2166e639c49e50 "
        "1\n\"眉\" all 0 1 0\nend\n"}});
    discover_installed_equipment();
    init_player();
    equip(0x550000, model, {1, 0, 0, 0, 0, 0, 1}, MHWI_WAIST);
    equip(0x400000, bodyModel, {1, 1});
    MHWI_EquipmentInfo body{}, waist{};
    assert(MHWI_EquipmentAt(MHWI_BODY, &body));
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist));
    assert(MHWI_SetEquipmentKey(waist.generation, 1, 0, .6f));
    panel::Preview preview;
    assert(preview.api.connect(GetModuleHandleW(nullptr)));
    assert(preview.select(waist.generation, 1));
    assert(preview.names == std::vector<std::string>{"加宽"});
    float weight{};
    assert(preview.read(0, weight) && weight == .6f);
    std::puts("PASS first panel read sees independent writer's 0.6");
    assert(preview.set(0, .8f) == MHWI_GROUP_ACCEPTED);
    preview = {};
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 0, &weight) && weight == .8f);
    assert(preview.api.connect(GetModuleHandleW(nullptr)));
    assert(preview.select(waist.generation, 1));
    assert(preview.read(0, weight) && weight == .8f);
    std::puts("PASS adjust to 0.8, close and reopen");
    fixture("2\n\"收紧\" all -1 0 0\nend\n\"加宽\" all 6 0 0\nend\n");
    assert(preview.reload() == MHWI_PREVIEW_LOADED);
    assert(preview.set(0, 1.f) != MHWI_GROUP_ACCEPTED);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist));
    assert(preview.select(waist.generation, 1));
    assert((preview.names == std::vector<std::string>{"收紧", "加宽"}));
    assert(preview.read(0, weight) && weight == 0);
    assert(preview.read(1, weight) && weight == .8f);
    using facial_expression::SampleState;
    using facial_expression::mouthChannel;
    facial_expression::Expressions expressions;
    auto api = preview.api;
    api.weight = read_weight;
    api.write = write_weights;
    api.mesh = read_mesh;
    uint64_t now = 1000;
    const auto tick = [&] { expressions.apply(api, now++); };
    const auto eye_sample = [&](float left, float right) {
        expressions.sample(SampleState::Valid, {left, right}, player, now);
    };

    const std::string headModel("pl/f_equip/pl004_0000/helm/mod/f_helm004_0000.mod3");
    equip(0x710000, headModel.c_str(), {1,1,1,1}, MHWI_HEAD);
    MHWI_EquipmentInfo head{};
    assert(MHWI_EquipmentAt(MHWI_HEAD, &head));
    auto& headPreview = installed_equipment.previews.try_emplace({headModel, 2}).first->second;
    headPreview.data.slot = "head";
    headPreview.data.geometry.record = 2;
    headPreview.data.keys.resize(3);
    headPreview.data.keys[0].name = "mouth";
    headPreview.data.keys[1].name = "left";
    headPreview.data.keys[2].name = "right";
    headPreview.weights = {.25f, .1f, .2f};
    const facial_expression::ExpressionKey waistKey{MHWI_WAIST, 1, model, "加宽"};
    const facial_expression::ExpressionKey waistFirst{MHWI_WAIST, 0, model, "眉"};
    const facial_expression::ExpressionKey bodyKey{MHWI_BODY, 0, bodyModel, "眉"};
    const facial_expression::ExpressionKey mouth{MHWI_HEAD, 2, headModel, "mouth"};
    const facial_expression::ExpressionKey lid{MHWI_HEAD, 2, headModel, "left"};
    const facial_expression::ExpressionKey right{MHWI_HEAD, 2, headModel, "right"};
    const auto waistWear = api.wear(waist.generation);
    const auto headWear = api.wear(head.generation);
    assert(MHWI_SetEquipmentKey(waist.generation, 1, 1, .25f));
    assert(MHWI_SetEquipmentKey(waist.generation, 0, 0, .125f));
    assert(MHWI_SetEquipmentKey(body.generation, 0, 0, .4f));

    expressions.enable(true);
    expressions.enableMouth(true);
    expressions.select(waistKey, 0, true);
    expressions.select(waistFirst, 0, true);
    expressions.select(bodyKey, mouthChannel, true);
    expressions.select(mouth, mouthChannel, true);
    expressions.select(lid, 0, true);
    expressions.select(right, 1, true);
    expressions.select(lid, 1, true);
    eye_sample(.8f, .6f);
    expressions.mouthPlayer = player;
    expressions.sampleMouth(SampleState::Valid);
    expressions.mouthScore.opening = .75;
    tick();
    assert(acceptedWrites.size() == 6 && expressions.bindings.size() == 6 && reads == 6);
    expect_weight(waist.generation, 0, 0, .8f);
    expect_weight(waist.generation, 1, 1, .8f);
    expect_weight(head.generation, 2, 1, .8f);
    expect_weight(head.generation, 2, 2, .6f);
    expect_weight(head.generation, 2, 0, .75f);
    expect_weight(body.generation, 0, 0, .75f);
    assert(expressions.controls(waistWear, 1, waistKey.name));
    expressions.mouthScore.opening = 0;
    tick();
    assert(reads == 6 && expressions.controls(headWear, 2, mouth.name));
    expect_weight(head.generation, 2, 0, 0);
    expect_weight(body.generation, 0, 0, 0);

    expressions.sampleMouth(SampleState::InvalidIdentity);
    tick();
    expect_weight(head.generation, 2, 0, .25f);
    expect_weight(body.generation, 0, 0, .4f);
    expect_weight(waist.generation, 1, 1, .8f);
    assert(!expressions.controls(headWear, 2, mouth.name));
    assert(MHWI_SetEquipmentKey(head.generation, 2, 0, .45f));
    expressions.mouthScore.opening = .75;
    expressions.sampleMouth(SampleState::Valid);
    tick();
    expect_weight(head.generation, 2, 0, .75f);
    assert(reads == 8);
    expressions.select(mouth, mouthChannel, false);
    tick();
    expect_weight(head.generation, 2, 0, .45f);
    assert(!expressions.controls(headWear, 2, mouth.name));
    expect_weight(body.generation, 0, 0, .75f);
    expressions.enableMouth(false);
    tick();
    expect_weight(body.generation, 0, 0, .4f);
    std::puts("PASS one batch across three slots, two waist meshes and multiple keys per channel; zero, invalid signal, editing and re-acquisition");

    eye_sample(.35f, .6f);
    tick();
    now += 39;
    expressions.sample(SampleState::Phase, {}, player, now);
    tick();
    expect_weight(waist.generation, 1, 1, .35f);
    rejectHandle = waist.generation;
    rejectMesh = 1;
    expressions.sample(SampleState::Phase, {}, player, now);
    tick();
    expect_weight(waist.generation, 1, 1, .35f);
    expect_weight(waist.generation, 0, 0, .125f);
    expect_weight(head.generation, 2, 1, .1f);
    expect_weight(head.generation, 2, 2, .2f);
    assert(expressions.controls(waistWear, 1, waistKey.name));
    assert(!expressions.controls(waistWear, 0, waistFirst.name));

    // The failed restore survives a same-wear reload that retains the last auto value by name.
    fixture("2\n\"加宽\" all 6 0 0\nend\n\"收紧\" all -1 0 0\nend\n");
    assert(MHWI_ReloadEquipmentPreviewChecked(waist.generation, 1) == MHWI_PREVIEW_LOADED);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist) && api.wear(waist.generation) == waistWear);
    expect_weight(waist.generation, 1, 0, .35f);
    rejectHandle = 0;
    incompleteHandle = waist.generation;
    tick();
    expect_weight(waist.generation, 1, 0, .35f);
    assert(expressions.controls(waistWear, 1, waistKey.name));
    incompleteHandle = 0;
    now += 100;
    tick();
    expect_weight(waist.generation, 1, 0, .25f);
    expect_weight(waist.generation, 1, 1, 0);
    assert(!expressions.controls(waistWear, 1, waistKey.name));

    // Change the wear between collecting this batch and entering the Runtime API.
    eye_sample(.6f, .9f);
    tick();
    reEquipModel = model;
    eye_sample(.7f, .95f);
    tick();
    expect_weight(head.generation, 2, 1, .7f);
    expect_weight(head.generation, 2, 2, .95f);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist) && api.wear(waist.generation) != waistWear);
    expect_weight(waist.generation, 1, 0, 0);
    assert(!expressions.controls(api.wear(waist.generation), 1, waistKey.name));
    assert(MHWI_SetEquipmentKey(waist.generation, 1, 0, .45f));
    tick();
    expect_weight(waist.generation, 1, 0, .7f);
    expressions.enable(false);
    tick();
    expect_weight(waist.generation, 1, 0, .45f);
    expect_weight(head.generation, 2, 1, .1f);
    assert(!expressions.hasControl());

    // Removing a key on reload ends its ownership even if restoration was pending.
    expressions.enable(true);
    eye_sample(.9f, .8f);
    tick();
    assert(expressions.controls(api.wear(waist.generation), 1, waistKey.name));
    fixture("1\n\"收紧\" all -1 0 0\nend\n");
    assert(MHWI_ReloadEquipmentPreviewChecked(waist.generation, 1) == MHWI_PREVIEW_LOADED);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist));
    expressions.enable(false);
    tick();
    expect_weight(waist.generation, 1, 0, 0);
    assert(!expressions.hasControl());
    std::puts("PASS isolated restore retry, same-wear named reload, stale batch recovery, changed wear, removed key and controlled stop");

    fixture("2\n\"收紧\" all -1 0 0\nend\n\"加宽\" all 6 0 0\nend\n");
    assert(MHWI_ReloadEquipmentPreviewChecked(waist.generation,1) == MHWI_PREVIEW_LOADED);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist) && preview.select(waist.generation, 1));
    assert(preview.set(1,.8f) == MHWI_GROUP_ACCEPTED);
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
    view.mesh = 1;
    view.preview = preview;
    fixture("1\n\"加宽\" all 3 0 0\nend\n");
    assert(MHWI_ReloadEquipmentPreviewChecked(waist.generation, 1) == MHWI_PREVIEW_LOADED);
    view.edit(0, .2f);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist));
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 0, &weight) && weight == .8f);

    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1000, 700);
    unsigned char* pixels{};
    int width{}, height{};
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    auto expectStaleNotice = [&](const char* filename) {
        const auto transcript = dir / filename;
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
    equip(0x650000, "pl/f_equip/pl001_0000/wst/mod/f_wst001_0000.mod3", {1}, MHWI_WAIST);
    view.edit(1, .2f);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist) && waist.mesh_count == 1);
    uint32_t count = 99;
    assert(MHWI_EquipmentMesh(waist.generation, 0, &count) && !count);
    expectStaleNotice("after-wear.txt");
    ImGui::DestroyContext();
    std::puts("PASS rejected edit remains visible after external reload or changing to gear with no keys");
}
