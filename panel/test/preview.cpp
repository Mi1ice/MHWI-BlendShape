// Run the panel against the same equipment API implementation as the offline host.
#include "../../runtime/test/equipment_api_host.h"
#include "../View.hpp"

namespace {
uint64_t accepted_selection{};
std::vector<MHWI_EquipmentWrite> automatic_requests;
bool matchingSkin = true;
int query_evidence(uint64_t selection, uint32_t mesh, MHWI_MeshEvidence* out) {
    if (selection != accepted_selection || mesh != 2) return 0;
    *out = {48, 2, 189000, 96 * 24, 512, {}, {}, {}};
    auto digest = [](uint8_t (&outBytes)[32], std::string_view hex) {
        const std::string_view digits = "0123456789abcdef";
        for (size_t i = 0; i < sizeof(outBytes); ++i)
            outBytes[i] = static_cast<uint8_t>(16 * digits.find(hex[2*i]) + digits.find(hex[2*i+1]));
    };
    digest(out->vertices, "70ec1d41b853d7cb7f851ed7ab67cf44814faeb6912e15b2c752e3bec55ff6da");
    digest(out->bones, "94b9e31c42eb4787dec7d53562a96d8f3ec70ed20c58d5578059739f1dc4414b");
    digest(out->mapping, "8df48d5c4234299b432fda9cefc53f40997cb7980fc5c15e2329920ecd22e984");
    if (!matchingSkin) out->vertices[0] ^= 1;
    return 1;
}

int accept_override(uint64_t evidence, uintptr_t source, const MHWI_EquipmentWrite* writes,
                    uint32_t count, uint8_t* accepted) {
    automatic_requests.clear();
    for (uint32_t i = 0; i < count; ++i) {
        accepted[i] = evidence == 48 && source == player && writes[i].handle == accepted_selection && writes[i].mesh == 2;
        if (accepted[i]) automatic_requests.push_back(writes[i]);
    }
    return 1;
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
    facial_expression::Expressions eyes;
    const facial_expression::ExpressionKey unsupported{MHWI_WAIST, 1, model, "加宽"};
    uint64_t now = 1000;
    eyes.enable(true);
    eyes.select(unsupported, 0, true);
    eyes.sample(SampleState::Valid, {.25f,.8f}, player, now);
    assert(preview.api.evidence && preview.api.overrideWeights);
    eyes.apply(preview.api, now);
    assert(!eyes.controlledWeight(waist.generation, 1, 1, weight));
    assert(preview.read(1, weight) && weight == .8f);

    const std::string headModel(facial_expression::auditedModel);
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
    const facial_expression::ExpressionKey mouth{MHWI_HEAD, 2, headModel, "mouth"};
    const facial_expression::ExpressionKey lid{MHWI_HEAD, 2, headModel, "left"};
    const facial_expression::ExpressionKey right{MHWI_HEAD, 2, headModel, "right"};
    eyes.enableMouth(true);
    eyes.select(lid, 0, true);
    eyes.select(right, 1, true);
    eyes.select(lid, 1, true);
    eyes.select(mouth, facial_expression::mouthChannel, true);
    eyes.select(lid, facial_expression::mouthChannel, true);

    auto api = preview.api;
    api.evidence = query_evidence;
    api.overrideWeights = accept_override;
    accepted_selection = head.generation;
    auto tick = [&] { eyes.apply(api, now); };
    eyes.mouthPlayer = player;
    eyes.sampleMouth(SampleState::Valid);
    eyes.mouthScore.opening = .6;
    tick();
    assert(eyes.bindings.size() == 4 && automatic_requests.size() == 3);
    assert(eyes.controlledWeight(head.generation, 2, 0, weight) && weight == .6f);
    assert(eyes.controlledWeight(head.generation, 2, 1, weight) && weight == .25f);
    assert(eyes.controlledWeight(head.generation, 2, 2, weight) && weight == .8f);
    eyes.mouthScore.opening = 0;
    tick();
    assert(eyes.controlledWeight(head.generation, 2, 0, weight) && weight == 0);
    matchingSkin = false;
    tick();
    assert(automatic_requests.empty() && !eyes.controlledWeight(head.generation, 2, 2, weight));
    matchingSkin = true;

    eyes.sampleMouth(SampleState::InvalidIdentity);
    tick();
    assert(automatic_requests.size() == 2 && !eyes.controlledWeight(head.generation, 2, 0, weight));
    now += 40;
    eyes.sample(SampleState::Phase, {}, player, now);
    tick();
    assert(eyes.controlledWeight(head.generation, 2, 2, weight) && weight == .8f);
    eyes.sample(SampleState::Phase, {}, player, ++now);
    tick();
    assert(automatic_requests.empty() && !eyes.controlledWeight(head.generation, 2, 2, weight));
    equip(0x720000, headModel.c_str(), {1,1,1,1}, MHWI_HEAD);
    std::swap(headPreview.data.keys[1], headPreview.data.keys[2]);
    assert(MHWI_EquipmentAt(MHWI_HEAD, &head));
    accepted_selection = head.generation;
    eyes.sample(SampleState::Valid, {.25f,.8f}, player, ++now);
    tick();
    assert(automatic_requests.empty()); // Cached selection is stale.
    now += 101;
    tick();
    assert(eyes.controlledWeight(head.generation, 2, 1, weight) && weight == .8f);
    assert(eyes.controlledWeight(head.generation, 2, 2, weight) && weight == .25f);
    eyes.enable(false);
    tick();
    assert(automatic_requests.empty() && !eyes.controlledWeight(head.generation, 2, 1, weight));
    assert(MHWI_GetEquipmentKeyWeight(waist.generation, 1, 1, &weight) && weight == .8f);
    std::puts("PASS expression binding: three channels, valid zero, altered skin, stale selection, phase hold, loss and release");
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
