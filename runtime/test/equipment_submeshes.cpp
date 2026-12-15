#include "equipment_api_host.h"
#include "../../examples/equipment_command.h"
#include <sstream>
#include "../src/equipment_startup.inc"

namespace fs = std::filesystem;
using namespace mhwi::equipment;
namespace {
constexpr char arms[] = "pl/m_equip/pl001_0000/arm/mod/m_arm001_0000.mod3";
const EquipmentCommandApi commands{MHWI_SetEquipmentKey, MHWI_SetEquipmentKeys, MHWI_GetEquipmentKeyWeight,
    MHWI_ReloadEquipmentPreviewChecked, MHWI_EquipmentMesh, MHWI_EquipmentKeyName, MHWI_EquipmentWear};

std::string command(const std::string& text, const EquipmentCommandApi& api = commands) {
    std::istringstream input("1 " + text);
    std::ostringstream reply;
    uint64_t sequence = 0;
    assert(!run_equipment_command(input, reply, sequence, api) && sequence == 1);
    return reply.str();
}

void expect_named(uint64_t selection, unsigned mesh, const std::string& label, float weight,
                  const char* result, const EquipmentCommandApi& api = commands) {
    std::ostringstream request;
    request << selection << ' ' << mesh << ' ' << std::quoted(label) << ' ' << weight;
    const auto reply = command(request.str(), api);
    assert(reply.find(std::string("result=") + result) != std::string::npos);
}

MHWI_EquipmentInfo current(unsigned part) {
    MHWI_EquipmentInfo info{};
    assert(MHWI_EquipmentAt(part, &info));
    return info;
}
void wear(const fs::path& stock, const std::string& model, unsigned part) {
    const auto bytes = read_model(stock, model);
    const auto table = field<uint64_t>(bytes.data()+72);
    std::vector<uint16_t> masks;
    for (unsigned i = 0; i < field<uint16_t>(bytes.data()+8); ++i)
        masks.push_back(field<uint16_t>(bytes.data()+table+80*i+8));
    equip(0x500000 + 0x10000 * part, model.c_str(), masks, part);
}
uint32_t named(uint64_t selection, unsigned mesh, const std::string& name) {
    unsigned keys{};
    assert(MHWI_EquipmentMesh(selection, mesh, &keys));
    for (unsigned k = 0; k < keys; ++k) {
        const auto size = MHWI_EquipmentKeyName(selection, mesh, k, nullptr, 0);
        std::vector<char> text(size);
        assert(size && MHWI_EquipmentKeyName(selection, mesh, k, text.data(), size) == size);
        if (name == text.data()) return k;
    }
    assert(false);
    return UINT_MAX;
}
using Reader = bool (*)(unsigned, unsigned, const char*, float*);
Reader read_weight;
void expect_weight(unsigned part, unsigned mesh, const std::string& name, float expected) {
    float observed = -1;
    assert(read_weight(part, mesh, name.c_str(), &observed));
    assert(observed == expected);
}
void check_status(uint64_t selection, unsigned mesh, unsigned expected) {
    uint32_t status = UINT_MAX;
    assert(MHWI_EquipmentMeshStatus(selection, mesh, &status) && status == expected);
}
}

extern "C" __declspec(dllexport) void wear_v3_fixture() {
    assert(load_equipment_files(GetModuleHandleW(L"equipment-host.dll")));
    init_player();
    wear(installed_equipment.native, "PL\\M_EQUIP\\pl001_0000\\arm\\mod\\M_arm001_0000.MOD3", MHWI_ARMS);
}

extern "C" __declspec(dllexport) void change_v3_wear(unsigned part, const char* model) {
    wear(installed_equipment.native, model, part);
}

extern "C" __declspec(dllexport) void test_submeshes(int argc, char** argv, Reader reader) {
    _set_error_mode(_OUT_TO_STDERR);
    read_weight = reader;
    assert(argc == 5); // stock tree, equipment exports, packed index, fresh output
    const fs::path stock = argv[1], exports = argv[2], output = argv[4];
    installed_equipment.native = output / "nativePC";
    const auto directory = (installed_equipment.native / arms).parent_path();
    std::ifstream packed(argv[3]);
    assert(packed);
    installed_equipment.packed.read(packed);
    std::cout << "stock models=" << installed_equipment.packed.digests.size()
              << " records=" << installed_equipment.packed.records.size() << '\n';
    for (const auto& entry : fs::recursive_directory_iterator(exports)) {
        if (entry.path().extension() != ".mhwishape") continue;
        const auto file = installed_equipment.native / entry.path().lexically_relative(exports);
        fs::create_directories(file.parent_path());
        fs::copy_file(entry.path(), file);
    }
    discover_installed_equipment();
    assert(file_errors.empty() && installed_equipment.previews.size() == 7);
    init_player();
    const std::map<std::string, unsigned> parts{{"head",MHWI_HEAD},{"arms",MHWI_ARMS},{"body",MHWI_BODY},
                                               {"waist",MHWI_WAIST},{"legs",MHWI_LEGS}};
    for (const auto& [id, preview] : installed_equipment.previews) {
        const auto part = parts.at(preview.data.slot);
        wear(stock, id.first, part);
        const auto info = current(part);
        check_status(info.generation, id.second, MHWI_DATA_LOADED);
        assert(std::string(info.model_path) == id.first);
        uint32_t count{};
        assert(MHWI_EquipmentMesh(info.generation, id.second, &count) && count == preview.data.keys.size());
        for (const auto& key : preview.data.keys) expect_weight(part, id.second, key.name, 0);
        std::cout << info.model_path << " LOD0/" << id.second << " record=" << preview.data.geometry.record
                  << " keys=" << count << '\n';
    }
    auto writer = current(MHWI_ARMS).generation;
    const auto identity = MHWI_EquipmentWear(writer);
    uint32_t zero = 99;
    assert(current(MHWI_ARMS).mesh_count > 2 && MHWI_EquipmentMesh(writer, 2, &zero) && !zero);
    check_status(writer, 2, MHWI_DATA_UNCONFIGURED);
    const auto body = current(MHWI_BODY).generation;
    MHWI_EquipmentWrite group[] = {{body,0,0,.5f}, {writer,0,named(writer,0,"lift"),.25f},
        {writer,1,named(writer,1,"lift"),.6f}, {writer,1,named(writer,1,u8"拉伸"),.7f},
        {writer,1,named(writer,1,"corner"),.8f}};
    assert(MHWI_SetEquipmentKeys(group, 5, nullptr) == MHWI_GROUP_ACCEPTED);
    expect_weight(MHWI_ARMS,0,"lift",.25f);
    expect_weight(MHWI_ARMS,1,"lift",.6f);
    expect_weight(MHWI_ARMS,1,u8"拉伸",.7f);
    expect_weight(MHWI_ARMS,1,"corner",.8f);
    expect_named(writer,1,u8"拉伸",.375f,"accepted");
    expect_weight(MHWI_ARMS,1,u8"拉伸",.375f);
    expect_named(writer,1,"LIFT",1,"not_found");
    expect_named(writer,1,"lift",2,"rejected");
    expect_named(writer,2,"lift",1,"not_found");
    expect_named(writer,999,"lift",1,"rejected");
    expect_named(writer,1,"lift",.875f,"accepted");
    expect_weight(MHWI_ARMS,1,"lift",.875f);
    expect_weight(MHWI_ARMS,0,"lift",.25f);
    expect_weight(MHWI_BODY,0,"lift",.5f);
    expect_named(writer,1,"lift",.6f,"accepted");
    std::cout << "independent reader: arm 0/lift=.25, 1/lift=.6, 1/stretch=.375, 1/corner=.8; mesh 2 empty\n";

    const DrawTarget a{MHWI_ARMS,1}, b{MHWI_ARMS,0};
    sample_equipment_weights({a,b,{MHWI_BODY,0}});
    const auto revision = frame_records().at(a).revision;
    const auto wear_id = frame_records().at(a).wear;
    const auto lift = named(writer,1,"lift");
    const auto other_lift = named(writer,0,"lift");
    assert(frame_records().at(a).weights.at(lift)==.6f && frame_records().at(b).weights.at(other_lift)==.25f);
    const MHWI_EquipmentWrite waiting[]{{writer,1,lift,.6f}, {writer,0,other_lift,.5f}};
    assert(MHWI_SetEquipmentKeys(waiting,2,nullptr)==MHWI_GROUP_ACCEPTED);
    expect_weight(MHWI_ARMS,0,"lift",.5f);
    assert(frame_records().at(b).weights.at(other_lift)==.25f);

    const auto file = directory / "m_arm001_0000.mhwishape";
    const auto copy = installed_equipment.native / arms;
    fs::create_directories(copy.parent_path());
    fs::copy_file(stock / arms, copy);
    auto blocks = fixture_blocks(file);
    auto header = blocks.at(1).substr(0,blocks.at(1).find('\n'));
    header.replace(header.rfind(' ')+1, std::string::npos, "3");
    const std::string added = u8"拉伸 \"A\"";
    std::ostringstream updated;
    updated << header << '\n' << std::quoted(added)
                        << " all 0 9 0\nend\n\"corner\" all 0 8 0\nend\n\"lift\" all 0 7 0\nend\n";
    const auto sibling_block = blocks.at(0);
    // Shift block 1 and make block 0 unparseable. Reload 1 must consult the new directory only.
    blocks[0] = "damaged sibling body\n";
    blocks[1] = updated.str();
    write_fixture(file,blocks);
    // Change the real catalogue after name lookup, immediately before the public group write.
    auto reload_before_submit = commands;
    reload_before_submit.group = [](const MHWI_EquipmentWrite* writes, uint32_t count, uint32_t* failed) {
        assert(MHWI_ReloadEquipmentPreviewChecked(writes->handle,writes->mesh) == MHWI_PREVIEW_LOADED);
        return MHWI_SetEquipmentKeys(writes,count,failed);
    };
    expect_named(writer,1,"lift",1,"stale",reload_before_submit);
    const auto stale = writer;
    writer = current(MHWI_ARMS).generation;
    assert(writer != stale && MHWI_EquipmentWear(writer) == identity);
    assert(!MHWI_SetEquipmentKey(stale,1,0,1));
    assert(named(writer,1,"lift") == 2);
    expect_weight(MHWI_ARMS,1,added,0);
    expect_weight(MHWI_ARMS,1,"lift",.6f);
    expect_weight(MHWI_ARMS,1,"corner",.8f);
    expect_weight(MHWI_ARMS,0,"lift",.5f);
    assert(!frame_records().count(a) && frame_records().at(b).weights.at(other_lift)==.25f);
    assert(requested_groups.at(a)==TargetSet({a,b}) && requested_groups.at(b)==requested_groups.at(a));
    sample_equipment_weights({a});
    const auto& held = frame_records().at(a);
    assert(held.wear==wear_id && held.revision==revision+1 && held.requested && held.weights==std::vector<float>(3));
    assert(frame_records().at(b).requested && frame_records().at(b).weights.at(other_lift)==.25f);
    assert(!equipment_weights.is_current(fixture_frame,a,wear_id,revision));
    assert(!equipment_weights.is_current(fixture_frame,a,wear_id+1,revision+1));
    assert(!equipment_weights.is_current(fixture_frame-1,a,wear_id,revision+1));
    sample_equipment_weights({a,b});
    assert(requested_groups.empty() && frame_records().at(a).weights.at(2)==.6f &&
           frame_records().at(b).weights.at(other_lift)==.5f);
    std::cout << "PASS reordered group wear=" << wear_id << " revision=" << revision << "->" << revision+1
              << " frames=" << fixture_frame-1 << "," << fixture_frame << " held=0,.25 ready=.6,.5 requested=1,1\n";
    assert(MHWI_SetEquipmentKey(writer,0,other_lift,.25f));
    expect_weight(MHWI_ARMS,0,"lift",.25f);
    expect_named(stale,1,"lift",1,"stale");
    expect_named(writer,1,"lift",.65f,"accepted");
    expect_named(writer,1,added,.125f,"accepted");
    expect_weight(MHWI_ARMS,1,added,.125f);
    const auto& preview = installed_equipment.previews.at({arms,1});
    assert(preview.data.keys[2].offset_at(0)[1] == 7);
    blocks[0] = sibling_block;
    write_fixture(file,blocks);
    const auto valid = output / "reordered.mhwishape";
    fs::copy_file(file, valid);
    // A V4 containing only another ordinal cannot replace the registered preview.
    write_fixture(file,{{0,blocks.at(0)}});
    assert(MHWI_ReloadEquipmentPreviewChecked(writer,1) == MHWI_PREVIEW_RETAINED_INVALID);
    expect_weight(MHWI_ARMS,1,"lift",.65f);
    std::ofstream(file) << "broken\n";
    assert(MHWI_ReloadEquipmentPreviewChecked(writer,1) == MHWI_PREVIEW_RETAINED_INVALID);
    const auto reload_command = "reload " + std::to_string(writer) + " 1";
    assert(command(reload_command).find("invalid shape file; still previewing last successful version") != std::string::npos);
    { std::ifstream disk(file); std::string line; assert(std::getline(disk,line) && line == "broken"); }
    fs::remove(file);
    assert(MHWI_ReloadEquipmentPreviewChecked(writer,1) == MHWI_PREVIEW_RETAINED_UNREADABLE);
    fs::copy_file(valid,file);
    auto raw = read_model(stock, arms);
    const auto& g = preview.data.geometry;
    const auto position = field<uint64_t>(raw.data()+80) + g.vertex_data_offset_bytes;
    raw[position] ^= 1;
    std::ofstream(copy, std::ios::binary).write(reinterpret_cast<const char*>(raw.data()),raw.size());
    assert(MHWI_ReloadEquipmentPreviewChecked(writer,1) == MHWI_PREVIEW_RETAINED_BASE_MISMATCH);
    assert(current(MHWI_ARMS).generation == writer && preview.data.keys[2].offset_at(0)[1] == 7);
    expect_weight(MHWI_ARMS,1,"lift",.65f);
    expect_weight(MHWI_ARMS,0,"lift",.25f);
    float value{};
    assert(MHWI_GetEquipmentKeyWeight(body,0,0,&value) && value == .5f);
    std::cout << "reload: lift index 0->2 delta.y=7 weight=.6, new=0, corner=.8; retained invalid/unreadable/mismatch at .65\n";
    raw[position] ^= 1;
    const auto index = field<uint64_t>(raw.data()+88) + 2ull*g.first_index;
    std::swap_ranges(raw.begin()+index,raw.begin()+index+2,raw.begin()+index+2);
    std::ofstream(copy,std::ios::binary).write(reinterpret_cast<const char*>(raw.data()),raw.size());
    assert(MHWI_ReloadEquipmentPreviewChecked(writer,1) == MHWI_PREVIEW_RETAINED_BASE_MISMATCH);
    // Restore the base and verify that the same selection can retry.
    fs::copy_file(stock / arms, copy, fs::copy_options::overwrite_existing);
    assert(MHWI_ReloadEquipmentPreviewChecked(writer,1) == MHWI_PREVIEW_LOADED);
    writer = current(MHWI_ARMS).generation;
    auto swap_before_submit = commands;
    swap_before_submit.group = [](const MHWI_EquipmentWrite* writes, uint32_t count, uint32_t* failed) {
        equip(0x900000,"pl/f_equip/other/arm/mod/other",{1},MHWI_ARMS);
        return MHWI_SetEquipmentKeys(writes,count,failed);
    };
    expect_named(writer,1,"lift",1,"stale",swap_before_submit);
    MHWI_EquipmentWrite stale_group[] = {{body,0,0,1}, {writer,1,2,1}};
    uint32_t failed{};
    assert(MHWI_SetEquipmentKeys(stale_group,2,&failed) == MHWI_GROUP_STALE && failed == MHWI_ARMS);
    assert(MHWI_GetEquipmentKeyWeight(body,0,0,&value) && value == .5f);
    wear(stock,arms,MHWI_ARMS);
    const auto again = current(MHWI_ARMS);
    assert(MHWI_EquipmentWear(again.generation) != identity);
    assert(MHWI_SetEquipmentKeys(stale_group,2,&failed) == MHWI_GROUP_STALE && failed == MHWI_ARMS);
    assert(MHWI_GetEquipmentKeyWeight(body,0,0,&value) && value == .5f);
    expect_weight(MHWI_ARMS,0,"lift",0);
    expect_weight(MHWI_ARMS,1,"lift",0);
    expect_named(again.generation,1,"lift",.75f,"accepted");
    expect_weight(MHWI_ARMS,1,"lift",.75f);
    equip(0x750000,arms,{1,1},MHWI_ARMS);
    check_status(current(MHWI_ARMS).generation,1,MHWI_DATA_BASE_MISMATCH);
    wear(stock,arms,MHWI_ARMS);
    std::cout << "stale group: failed arms, body retained .5; re-equipped both arm meshes zero\n";
    remove_fixture_wears();
    installed_equipment.previews.clear();
    mhwi::draw_geometry.clear();
    std::ofstream(copy,std::ios::binary).write(reinterpret_cast<const char*>(raw.data()),raw.size());
    discover_installed_equipment();
    assert(file_errors.size() == 1 && fs::u8path(file_errors.front().path) == file);
    writer = current(MHWI_ARMS).generation;
    check_status(writer,1,MHWI_DATA_BASE_MISMATCH);
    check_status(writer,0,MHWI_DATA_LOADED);
    std::cout << "fresh discovery: changed loose topology rejects only mesh 1; six other targets loaded\n";
    const auto alternate = geometry_at(raw,1);
    const auto topo = header.find(alternate.topology);
    assert(topo == std::string::npos);
    header.replace(header.rfind(' ',header.rfind(' ')-1)+1,64,alternate.topology);
    blocks[1] = header + "\n\"new\" all 0 9 0\nend\n\"corner\" all 0 8 0\nend\n\"lift\" all 0 7 0\nend\n";
    write_fixture(file,blocks);
    remove_fixture_wear(MHWI_ARMS);
    assert(load_fixture_file(file,1));
    writer = current(MHWI_ARMS).generation;
    check_status(writer,1,MHWI_DATA_LOADED);
    assert(MHWI_SetEquipmentKey(writer,1,named(writer,1,"lift"),.4f));
    expect_weight(MHWI_ARMS,1,"lift",.4f);
    fs::remove(copy);
    assert(MHWI_ReloadEquipmentPreviewChecked(writer,1) == MHWI_PREVIEW_RETAINED_BASE_MISMATCH);
    std::cout << "replacement-specific key matches changed loose topology; stock reference rejects it\n";
    // A stock appearance absent from the embedded index can use independent extracted geometry.
    installed_equipment.packed.records.erase({arms,1});
    installed_equipment.packed.digests.erase(arms);
    fs::copy_file(exports / file.lexically_relative(installed_equipment.native), file, fs::copy_options::overwrite_existing);
    remove_fixture_wear(MHWI_ARMS);
    installed_equipment.previews.erase({arms,1});
    file_errors.clear();
    assert(!load_fixture_file(file,1));
    writer = current(MHWI_ARMS).generation;
    check_status(writer,1,MHWI_DATA_UNREADABLE);
    installed_equipment.extracted = stock;
    remove_fixture_wear(MHWI_ARMS);
    assert(load_fixture_file(file,1));
    writer = current(MHWI_ARMS).generation;
    check_status(writer,1,MHWI_DATA_LOADED);
    installed_equipment.extracted.clear();
    std::cout << "missing packed evidence: unavailable; independent extracted MOD3 matches record 6\n";

    remove_fixture_wears();
    const fs::path retired = output / "retired.mhwishape";
    for (const auto* version : {"MHWI_SHAPE_DATA_V1", "MHWI_SHAPE_DATA_V2"}) {
        std::ofstream(retired) << version << " f_body014_0000.mod3 0 0\n";
        installed_equipment.previews.clear();
        file_errors.clear();
        assert(!load_fixture_file(retired));
        assert(installed_equipment.previews.empty() && file_errors.size() == 1);
        assert(file_errors.front().status == MHWI_DATA_INVALID);
    }
    for (const auto* name : {"arms-poc6.mhwishape", "paolumu-poc5.mhwishape", "legacy-v1.mhwishape"}) {
        installed_equipment.previews.clear();
        file_errors.clear();
        assert(!load_fixture_file(fs::path("runtime/test/fixtures") / name));
        assert(installed_equipment.previews.empty() && file_errors.size() == 1);
        assert(file_errors.front().status == MHWI_DATA_INVALID);
    }
}
