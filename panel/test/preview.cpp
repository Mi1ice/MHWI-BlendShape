// Run the panel against the same equipment API implementation as the offline host.
#include "../../runtime/test/equipment_api_host.h"
#include "../View.hpp"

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
    discover_installed_equipment();
    init_player();
    equip(0x550000, model, {1, 0, 0, 0, 0, 0, 1}, MHWI_WAIST);
    MHWI_EquipmentInfo waist{};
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
