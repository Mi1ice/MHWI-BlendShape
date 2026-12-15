#include "equipment_api_host.h"
#include "../../examples/equipment_command.h"

int main(int argc, char** argv) {
    assert(argc == 4);
    std::ifstream packed(argv[2]);
    assert(packed);
    installed_equipment.packed.read(packed);
    namespace fs = std::filesystem;
    const auto root = fs::current_path() / ("equipment-files-" + std::to_string(GetCurrentProcessId()) +
                                            "-" + std::to_string(GetTickCount64()));
    assert(fs::create_directory(root));
    installed_equipment.native = root;
    fs::copy(fs::path(argv[1]) / "pl", root / "pl", fs::copy_options::recursive);
    constexpr char body_model[] = "pl/f_equip/pl024_0000/body/mod/f_body024_0000.mod3";
    const auto body_file = fs::path(root / body_model).replace_extension(".mhwishape");
    const auto both_body = fixture_blocks(body_file);
    const auto wrist_file = root / "pl/f_equip/pl014_0000/arm/mod/f_arm014_0000.mhwishape";
    auto wrist_blocks = fixture_blocks(wrist_file);
    assert(load_fixture_file(body_file));
    assert(load_fixture_file(body_file,1));
    assert(load_fixture_file(wrist_file));
    assert(installed_equipment.previews.size() == 3 && file_errors.empty());

    init_player();
    equip(0x400000, body_model, {1, 1});
    const std::string model = "pl/f_equip/pl014_0000/arm/mod/f_arm014_0000.mod3";
    equip(0x500000, model.c_str(), {1, 1}, true);
    MHWI_EquipmentInfo body{}, writer{}, reader{};
    assert(MHWI_EquipmentAt(MHWI_BODY, &body));
    assert(MHWI_EquipmentAt(MHWI_ARMS, &writer));
    uint32_t status{};
    assert(MHWI_EquipmentMeshStatus(writer.generation, 1, &status) && status == MHWI_DATA_UNCONFIGURED);
    assert(load_fixture_file(root / "pl/f_equip/pl024_0000/wst/mod/f_wst024_0000.mhwishape"));
    assert(installed_equipment.previews.size() == 4 && file_errors.empty());
    constexpr char waist_model[] = "pl/f_equip/pl024_0000/wst/mod/f_wst024_0000.mod3";
    const std::vector<uint16_t> masks{1,2,4,8,16,65504, 1,2,4,8,16,65504, 1,2,4,8,16,65504};
    equip(0x700000, waist_model, masks, MHWI_WAIST);
    MHWI_EquipmentInfo waist{};
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist) && waist.mesh_count == 3);
    assert(std::string(waist.model_path) == waist_model);
    for (unsigned mesh = 0; mesh < waist.mesh_count; ++mesh) {
        uint32_t count = 42;
        assert(MHWI_EquipmentMesh(waist.generation, mesh, &count) && count == (mesh == 0 ? 1u : 0u));
    }
    char name[8]{};
    assert(MHWI_EquipmentKeyName(body.generation, 1, 0, name, sizeof(name)) == 3 && std::string(name) == "up");
    assert(MHWI_EquipmentKeyName(waist.generation, 0, 0, name, sizeof(name)) == 3 && std::string(name) == "up");
    float value = -1;
    auto check_weights = [&](float chest_value, float waist_value) {
        assert(MHWI_GetEquipmentKeyWeight(body.generation, 1, 0, &value) && value == chest_value);
        assert(MHWI_GetEquipmentKeyWeight(waist.generation, 0, 0, &value) && value == waist_value);
    };
    const DrawTarget chest_draw{MHWI_BODY, 1}, waist_draw{MHWI_WAIST, 0};
    check_weights(0, 0);
    const DrawTarget wrist{MHWI_ARMS,0}, sibling{MHWI_BODY,0};
    sample_equipment_weights({});
    for (auto id : {chest_draw, waist_draw, wrist, sibling})
        assert(!frame_records().at(id).requested && frame_records().at(id).weights.at(0)==0);
    uint32_t failed = 99;
    MHWI_EquipmentWrite repeated[]{{body.generation,1,0,.75f}, {waist.generation,0,0,.25f},
                                    {body.generation,1,0,0}};
    assert(MHWI_SetEquipmentKeys(nullptr,1,&failed)==MHWI_GROUP_REJECTED && failed==MHWI_EQUIPMENT_SLOTS);
    failed = 99;
    assert(MHWI_SetEquipmentKeys(repeated,0,&failed)==MHWI_GROUP_REJECTED && failed==MHWI_EQUIPMENT_SLOTS);
    assert(MHWI_SetEquipmentKeys(repeated,3,&failed)==MHWI_GROUP_ACCEPTED && failed==MHWI_EQUIPMENT_SLOTS);
    check_weights(0,.25f);
    const auto original_groups = requested_groups;
    assert(original_groups.at(chest_draw)==TargetSet({chest_draw,waist_draw}));
    const MHWI_EquipmentWrite invalid[]{{waist.generation,0,1,0}, {body.generation,99,0,0},
        {writer.generation,1,0,0}, {writer.generation,0,0,NAN}, {writer.generation,0,0,INFINITY},
        {body.generation,1,0,-.1f}, {body.generation,1,0,1.1f}, {waist.generation+MHWI_EQUIPMENT_SLOTS,0,0,1}};
    for (const auto& bad : invalid) {
        const MHWI_EquipmentWrite batch[]{{writer.generation,0,0,.5f}, {body.generation,1,0,.5f}, bad};
        const auto result = MHWI_SetEquipmentKeys(batch,3,&failed);
        assert(result==(bad.handle==waist.generation+MHWI_EQUIPMENT_SLOTS ? MHWI_GROUP_STALE : MHWI_GROUP_REJECTED));
        assert(failed==bad.handle%MHWI_EQUIPMENT_SLOTS && requested_groups==original_groups);
        check_weights(0,.25f);
        assert(MHWI_GetEquipmentKeyWeight(writer.generation,0,0,&value) && value==0);
        std::cout << "reject result=" << result << " failed=" << failed << " requests=0,.25,0 groups=2\n";
    }
    repeated[0].weight = NAN;
    assert(MHWI_SetEquipmentKeys(repeated,3,&failed)==MHWI_GROUP_REJECTED && failed==MHWI_BODY);
    assert(requested_groups==original_groups && !frame_records().at(chest_draw).requested);
    sample_equipment_weights({chest_draw,waist_draw});
    assert(!frame_records().at(wrist).requested && frame_records().at(chest_draw).requested);
    assert(frame_records().at(chest_draw).weights[0]==0 && frame_records().at(waist_draw).weights[0]==.25f);
    assert(requested_groups.empty());
    std::cout << "PASS duplicate last zero, invalid overwritten item, atomic rejection, frame=" << fixture_frame
              << " samples=0,.25,0 requested=1,1,0\n";
    uint64_t serial = 0;
    auto group_command = [&](float chest_value, float waist_value) {
        EquipmentCommandApi api{};
        api.group = MHWI_SetEquipmentKeys;
        std::stringstream input;
        input << serial + 1 << " groupn 2 " << body.generation << " 1 0 " << chest_value
              << ' ' << waist.generation << " 0 0 " << waist_value;
        std::ostringstream reply;
        assert(!run_equipment_command(input, reply, serial, api));
        std::cout << reply.str();
        return reply.str();
    };
    assert(MHWI_SetEquipmentKey(body.generation, 1, 0, 0));
    assert(MHWI_SetEquipmentKey(waist.generation, 0, 0, 0));
    sample_equipment_weights({});
    assert(group_command(.8f, .6f) == "group 1 result=1\n");
    check_weights(.8f, .6f);
    assert(frame_records().at(chest_draw).weights.front() == 0 && frame_records().at(waist_draw).weights.front() == 0);
    sample_equipment_weights({chest_draw});
    assert(frame_records().at(chest_draw).weights.front() == 0 && frame_records().at(waist_draw).weights.front() == 0);
    sample_equipment_weights({chest_draw, waist_draw});
    assert(frame_records().at(chest_draw).weights.front() == .8f && frame_records().at(waist_draw).weights.front() == .6f);
    assert(MHWI_SetEquipmentKey(body.generation, 1, 0, 0));
    check_weights(0, .6f);
    assert(MHWI_SetEquipmentKey(body.generation, 1, 0, .8f));
    assert(MHWI_SetEquipmentKey(waist.generation, 0, 0, 0));
    check_weights(.8f, 0);
    assert(MHWI_SetEquipmentKey(waist.generation, 0, 0, .6f));
    const MHWI_EquipmentWrite abc[]{{body.generation,1,0,.8f}, {writer.generation,0,0,.25f},
                                    {waist.generation,0,0,.6f}};
    const MHWI_EquipmentWrite bd[]{{writer.generation,0,0,.5f}, {body.generation,0,0,0}};
    assert(MHWI_SetEquipmentKeys(abc,3,&failed)==MHWI_GROUP_ACCEPTED && failed==MHWI_EQUIPMENT_SLOTS);
    assert(requested_groups.at(wrist)==TargetSet({chest_draw,wrist,waist_draw}));
    assert(MHWI_SetEquipmentKeys(bd,2,&failed)==MHWI_GROUP_ACCEPTED && failed==MHWI_EQUIPMENT_SLOTS);
    assert(requested_groups.at(wrist)==TargetSet({wrist,sibling}) && requested_groups.at(sibling)==requested_groups.at(wrist));
    assert(requested_groups.at(chest_draw)==TargetSet({chest_draw,waist_draw}) &&
           requested_groups.at(waist_draw)==requested_groups.at(chest_draw));
    assert(MHWI_SetEquipmentKey(writer.generation,0,0,0));
    assert(requested_groups.at(wrist)==TargetSet{wrist} && requested_groups.at(sibling)==TargetSet{sibling});
    sample_equipment_weights({});
    assert(requested_groups.size()==2 && frame_records().at(chest_draw).weights[0]==.8f);
    assert(frame_records().at(wrist).requested && frame_records().at(wrist).weights[0]==0);
    ++fixture_frame; // No publication at this boundary. F-2 must never be reused.
    assert(!equipment_weights.samples(fixture_frame));
    sample_equipment_weights({});
    assert(frame_records().at(chest_draw).weights[0]==0 && frame_records().at(waist_draw).weights[0]==0);
    check_weights(.8f,.6f);
    equip(0x700000, "pl/f_equip/other/wst/mod/other", {1}, MHWI_WAIST);
    assert(group_command(.3f, 1.f) == "group 2 result=2 failed_part=waist\n");
    assert(requested_groups.size()==1 && requested_groups.at(chest_draw)==TargetSet{chest_draw});
    assert(!frame_records().count(waist_draw));
    sample_equipment_weights({});
    assert(requested_groups.empty() && frame_records().at(chest_draw).weights[0]==.8f);
    std::cout << "PASS ABC + BD, single B, gap zero, revoke C, frame=" << fixture_frame
              << " A=.8 B=0 D=0 groups=0\n";
    assert(!MHWI_SetEquipmentKey(waist.generation, 0, 0, 1));
    equip(0x700000, waist_model, masks, MHWI_WAIST);
    assert(MHWI_EquipmentAt(MHWI_WAIST, &waist));
    check_weights(.8f, 0);
    MHWI_EquipmentWrite group[] = {{body.generation, 1, 0, .3f}, {waist.generation, 0, 0, .6f}};
    assert(MHWI_SetEquipmentKeys(group, 2, nullptr) == MHWI_GROUP_ACCEPTED);
    check_weights(.3f, .6f);
    std::cout << "PASS Paolumu waist: LOD0 keys [1,0,0], independent up, stale wear rejected\n";
    assert(MHWI_GetEquipmentKeyWeight(writer.generation, 0, 0, &value) && value == 0);
    assert(MHWI_SetEquipmentKey(body.generation, 1, 0, .25f));
    assert(MHWI_SetEquipmentKey(writer.generation, 0, 0, .6f));

    assert(MHWI_EquipmentAt(MHWI_ARMS, &reader));
    assert(MHWI_GetEquipmentKeyWeight(reader.generation, 0, 0, &value) && value == .6f);
    runtime_ready.store(false); // Rendering stopped accepting submissions during this wear.
    assert(!MHWI_SetEquipmentKey(reader.generation, 0, 0, .8f));
    assert(MHWI_GetEquipmentKeyWeight(reader.generation, 0, 0, &value) && value == .6f);
    runtime_ready.store(true);
    assert(!MHWI_GetEquipmentKeyWeight(reader.generation, 1, 0, &value)); // zero-key mesh
    assert(!MHWI_GetEquipmentKeyWeight(reader.generation, 2, 0, &value));
    assert(!MHWI_GetEquipmentKeyWeight(reader.generation, 0, 1, &value));
    assert(!MHWI_GetEquipmentKeyWeight(reader.generation, 0, 0, nullptr));
    assert(value == .6f);

    equip(0x600000, "pl/f_equip/test/arm/mod/test", {1}, true);
    assert(!MHWI_SetEquipmentKey(writer.generation, 0, 0, 1));
    assert(!MHWI_GetEquipmentKeyWeight(reader.generation, 0, 0, &value) && value == .6f);
    assert(MHWI_GetEquipmentKeyWeight(body.generation, 1, 0, &value) && value == .25f);
    assert(MHWI_GetEquipmentKeyWeight(body.generation, 0, 0, &value) && value == 0);
    equip(0x500000, model.c_str(), {1, 1}, true);
    assert(MHWI_EquipmentAt(MHWI_ARMS, &reader) && reader.generation != writer.generation);
    assert(!MHWI_SetEquipmentKey(writer.generation, 0, 0, 1));
    assert(MHWI_GetEquipmentKeyWeight(reader.generation, 0, 0, &value) && value == 0);
    assert(MHWI_SetEquipmentKey(body.generation, 1, 0, .5f));
    std::cout << "PASS wrist initial=0 independent reader=0.6 re-equipped=0, body retained=0.25\n";

    assert(MHWI_SetEquipmentKey(reader.generation, 0, 0, .6f));
    const auto& file = body_file;
    auto check_body = [&](bool configured, uint32_t expected, unsigned error_mesh = 0) {
        file_errors.clear(); // Each install scenario represents a fresh startup.
        remove_fixture_wear(MHWI_BODY);
        installed_equipment.previews.erase({body_model, 0});
        installed_equipment.previews.erase({body_model, 1});
        if (configured) assert(!load_fixture_file(file,error_mesh));
        MHWI_EquipmentInfo info{};
        assert(MHWI_EquipmentAt(MHWI_BODY, &info) && info.mesh_count == 2);
        for (uint32_t mesh = 0; mesh < info.mesh_count; ++mesh) {
            uint32_t count = 99;
            assert(MHWI_EquipmentMesh(info.generation, mesh, &count) && count == 0);
            assert(MHWI_EquipmentMeshStatus(info.generation, mesh, &status) &&
                   status == (mesh == error_mesh && expected != MHWI_DATA_UNREADABLE ? expected : MHWI_DATA_UNCONFIGURED));
            assert(!MHWI_SetEquipmentKey(info.generation, mesh, 0, 1));
        }
        uint32_t code{};
        auto bytes = MHWI_EquipmentFileError(0, &code, nullptr, 0);
        if (expected == MHWI_DATA_UNCONFIGURED) assert(!bytes);
        else {
            assert(bytes && code == expected);
            char short_buffer = 'x';
            assert(MHWI_EquipmentFileError(0, &code, &short_buffer, 1) == bytes && short_buffer == 'x');
            std::vector<char> path(bytes);
            assert(MHWI_EquipmentFileError(0, &code, path.data(), bytes) == bytes);
            assert(path.data() == file.u8string());
        }
        assert(!MHWI_EquipmentFileError(1, &code, nullptr, 0));
        assert(MHWI_GetEquipmentKeyWeight(reader.generation, 0, 0, &value) && value == .6f);
    };
    check_body(false, MHWI_DATA_UNCONFIGURED);
    write_fixture(file,{{0,both_body.at(0)}});
    auto locked = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    assert(locked != INVALID_HANDLE_VALUE);
    check_body(true, MHWI_DATA_UNREADABLE);
    CloseHandle(locked);
    const auto body_header = both_body.at(0).substr(0,both_body.at(0).find('\n'));
    write_fixture(file,{{0,body_header+"\nbroken\n"}});
    check_body(true, MHWI_DATA_INVALID);
    {
        write_fixture(file,both_body);
        const auto model_path = root / body_model;
        fs::create_directories(model_path.parent_path());
        fs::copy_file(argv[3], model_path);
        assert(load_fixture_file(file));
        // Change only the first position of a real replacement at the same resource path.
        std::fstream model_file(model_path, std::ios::binary | std::ios::out | std::ios::in);
        uint64_t vb{};
        model_file.seekg(80);
        assert(model_file.read(reinterpret_cast<char*>(&vb), 8));
        model_file.seekg(vb);
        const auto byte = model_file.get();
        assert(byte != EOF);
        model_file.seekp(vb);
        model_file.put(static_cast<char>(byte ^ 1));
        model_file.close();
        check_body(true, MHWI_DATA_BASE_MISMATCH);
        // Drop the first triangle from the second LOD 0 range, keeping all remaining indices valid.
        fs::copy_file(argv[3], model_path, fs::copy_options::overwrite_existing);
        model_file.open(model_path, std::ios::binary | std::ios::out | std::ios::in);
        uint64_t table{};
        model_file.seekg(72);
        assert(model_file.read(reinterpret_cast<char*>(&table), sizeof(table)));
        uint32_t shifted{};
        model_file.seekg(table + 80 + 28);
        assert(model_file.read(reinterpret_cast<char*>(&shifted), sizeof(shifted)));
        uint32_t count{};
        assert(model_file.read(reinterpret_cast<char*>(&count), sizeof(count)) && count > 3);
        shifted += 3;
        count -= 3;
        model_file.seekp(table + 80 + 28);
        assert(model_file.write(reinterpret_cast<const char*>(&shifted), sizeof(shifted)));
        assert(model_file.write(reinterpret_cast<const char*>(&count), sizeof(count)));
        model_file.close();
        write_fixture(file,{{1,both_body.at(1)}});
        check_body(true, MHWI_DATA_BASE_MISMATCH, 1);
    }
    file_errors.clear();
    auto broken = wrist_file;
    std::ofstream(broken) << "broken header\n";
    assert(!load_fixture_file(broken));
    assert(MHWI_EquipmentFileError(0, &status, nullptr, 0) && status == MHWI_DATA_INVALID);
    assert(MHWI_GetEquipmentKeyWeight(reader.generation, 0, 0, &value) && value == .6f);
    assert(!MHWI_EquipmentMeshStatus(writer.generation, 0, &status) && status == MHWI_DATA_INVALID);
    // A separate startup with a damaged wrist record still admits the body file.
    fs::remove(root / body_model);
    write_fixture(file,both_body);
    remove_fixture_wear(MHWI_BODY);
    assert(load_fixture_file(body_file));
    assert(load_fixture_file(body_file,1));
    assert(MHWI_EquipmentAt(MHWI_BODY, &body));
    assert(MHWI_SetEquipmentKey(body.generation, 1, 0, .5f));
    const auto header = wrist_blocks.at(0).substr(0,wrist_blocks.at(0).find('\n'));
    write_fixture(broken,{{0,header+"\nbroken key\n"}});
    equip(0x700000, "pl/f_equip/other/arm/mod/other", {1}, true);
    assert(MHWI_EquipmentAt(MHWI_ARMS, &reader));
    const auto& wrist_model = model;
    installed_equipment.previews.erase({wrist_model, 0});
    file_errors.clear();
    assert(!load_fixture_file(broken));
    equip(0x500000, wrist_model.c_str(), {1, 1}, true);
    assert(MHWI_EquipmentAt(MHWI_ARMS, &reader));
    assert(MHWI_EquipmentMeshStatus(reader.generation, 0, &status) && status == MHWI_DATA_INVALID);
    assert(MHWI_EquipmentMeshStatus(reader.generation, 1, &status) && status == MHWI_DATA_UNCONFIGURED);
    assert(!MHWI_SetEquipmentKey(reader.generation, 0, 0, .5f));
    assert(MHWI_GetEquipmentKeyWeight(body.generation, 1, 0, &value) && value == .5f);
    // Change only the authored position fingerprint; keep the file otherwise valid.
    auto line = header;
    const auto hash_start = line.rfind(' ', line.rfind(' ', line.rfind(' ') - 1) - 1) + 1;
    line[hash_start] = line[hash_start] == '0' ? '1' : '0';
    write_fixture(broken,{{0,line+wrist_blocks.at(0).substr(header.size())}});
    file_errors.clear();
    assert(!load_fixture_file(broken));
    assert(MHWI_EquipmentMeshStatus(reader.generation, 0, &status) && status == MHWI_DATA_BASE_MISMATCH);
    assert(MHWI_GetEquipmentKeyWeight(body.generation, 1, 0, &value) && value == .5f);
    const std::string other_model = "pl/f_equip/pl001_0000/arm/mod/f_arm001_0000.mod3";
    broken = fs::path(root / other_model).replace_extension(".mhwishape");
    fs::create_directories(broken.parent_path());
    write_fixture(broken,{{0,header + "\n\"lift\" all 0 0 1\nend\n"}});
    file_errors.clear();
    assert(!load_fixture_file(broken));
    equip(0x800000, other_model.c_str(), {1}, true);
    assert(MHWI_EquipmentAt(MHWI_ARMS, &reader));
    assert(MHWI_EquipmentMeshStatus(reader.generation, 0, &status) && status == MHWI_DATA_BASE_MISMATCH);
    file_errors.clear();
    std::ofstream(broken) << "POC6_ARMS " << std::string(64, '0') << " 0 0\n\"lift\" all 0 0 1\nend\n";
    assert(!load_fixture_file(broken));
    assert(MHWI_EquipmentFileError(0, &status, nullptr, 0) && status == MHWI_DATA_INVALID);
    assert(load_fixture_file(root / "pl/f_equip/pl014_0000/helm/mod/f_helm014_0000.mhwishape"));
    constexpr char helm[] = "pl/f_equip/pl014_0000/helm/mod/f_helm014_0000.mod3";
    constexpr char other_helm[] = "pl/f_equip/pl024_0000/helm/mod/f_helm024_0000.mod3";
    const std::vector<uint16_t> head_masks{1,1,1,1,2,4,8,16,65504};
    equip(0x900000, helm, head_masks, MHWI_HEAD);
    MHWI_EquipmentInfo head{};
    assert(MHWI_EquipmentAt(MHWI_HEAD, &head) && std::string(head.model_path) == helm && head.mesh_count == 4);
    uint32_t keys{};
    for (unsigned i = 0; i < head.mesh_count; ++i)
        assert(MHWI_EquipmentMesh(head.generation, i, &keys) && keys == (i == 0 ? 1u : 0u));
    assert(MHWI_EquipmentKeyName(head.generation, 0, 0, name, sizeof(name)) == 5 && std::string(name) == "lift");
    for (const float weight : {0.f, 1.f, 0.f, .6f}) {
        assert(MHWI_SetEquipmentKey(head.generation, 0, 0, weight));
        assert(MHWI_GetEquipmentKeyWeight(head.generation, 0, 0, &value) && value == weight);
    }
    const auto old_head = head.generation;
    equip(0x900000, other_helm, {1,1,2}, MHWI_HEAD);
    assert(MHWI_EquipmentAt(MHWI_HEAD, &head) && std::string(head.model_path) == other_helm && head.mesh_count == 2);
    assert(!MHWI_SetEquipmentKey(old_head, 0, 0, 1));
    for (unsigned i = 0; i < head.mesh_count; ++i) {
        assert(MHWI_EquipmentMesh(head.generation, i, &keys) && keys == 0);
        assert(MHWI_EquipmentMeshStatus(head.generation, i, &status) && status == MHWI_DATA_UNCONFIGURED);
    }
    equip(0x900000, helm, head_masks, MHWI_HEAD);
    assert(MHWI_EquipmentAt(MHWI_HEAD, &head) && head.generation != old_head);
    assert(!MHWI_SetEquipmentKey(old_head, 0, 0, 1));
    assert(MHWI_GetEquipmentKeyWeight(head.generation, 0, 0, &value) && value == 0);
    // A second stock helm can load its own file without a loose replacement MOD3.
    const auto paolumu_head = fs::path(root / other_helm).replace_extension(".mhwishape");
    fs::create_directories(paolumu_head.parent_path());
    write_fixture(paolumu_head,{{0,"0 0 0 0 0 0 0 1841 8544 268224 72606 32 "
         "50415395377565110bc6ec630ec47f49588c08d6bb1df0d2d5a39c86ac907577 "
         "2274ce725efea148aca94bc48958ebe81b2bc07e9072a3f42f565d9f1df5d13c 1\n"
         "\"lift\" all 0 10 0\nend\n"}});
    assert(load_fixture_file(paolumu_head));
    equip(0x900000, other_helm, {1,1,2}, MHWI_HEAD);
    assert(MHWI_EquipmentAt(MHWI_HEAD, &head));
    assert(MHWI_EquipmentMesh(head.generation, 0, &keys) && keys == 1);
    std::cout << "PASS chainmail head: lift, zero, unconfigured appearance, stale wear, fresh zero weight\n";
    assert(load_fixture_file(root / "pl/f_equip/pl014_0000/leg/mod/f_leg014_0000.mhwishape"));
    constexpr char legs[] = "pl/f_equip/pl014_0000/leg/mod/f_leg014_0000.mod3";
    const std::vector<uint16_t> leg_masks{1,2,4,8,16,65504,1,2,4,8,16,65504};
    equip(0xa00000, legs, leg_masks, MHWI_LEGS);
    MHWI_EquipmentInfo leg{};
    assert(MHWI_EquipmentAt(MHWI_LEGS, &leg) && std::string(leg.model_path) == legs && leg.mesh_count == 2);
    assert(MHWI_EquipmentMesh(leg.generation, 0, &keys) && keys == 1);
    assert(MHWI_EquipmentMesh(leg.generation, 1, &keys) && keys == 0);
    assert(MHWI_EquipmentKeyName(leg.generation, 0, 0, name, sizeof(name)) == 5 && std::string(name) == "lift");
    assert(MHWI_SetEquipmentKey(head.generation, 0, 0, .6f));
    for (float w : {1.f, 0.f, .4f}) {
        assert(MHWI_SetEquipmentKey(leg.generation, 0, 0, w));
        assert(MHWI_GetEquipmentKeyWeight(leg.generation, 0, 0, &value) && value == w);
        assert(MHWI_GetEquipmentKeyWeight(head.generation, 0, 0, &value) && value == .6f);
    }
    const auto old_leg = leg.generation;
    equip(0xa00000, "pl/f_equip/pl024_0000/leg/mod/f_leg024_0000.mod3", {1}, MHWI_LEGS);
    assert(!MHWI_SetEquipmentKey(old_leg, 0, 0, 1));
    equip(0xa00000, legs, leg_masks, MHWI_LEGS);
    assert(MHWI_EquipmentAt(MHWI_LEGS, &leg) && leg.generation != old_leg);
    assert(!MHWI_SetEquipmentKey(old_leg, 0, 0, 1));
    assert(MHWI_GetEquipmentKeyWeight(leg.generation, 0, 0, &value) && value == 0);
    assert(MHWI_GetEquipmentKeyWeight(head.generation, 0, 0, &value) && value == .6f);
    std::cout << "PASS leg lift, same-name head isolation, stale wear and fresh zero weight\n";
    // Adding a second key preserves the first sampled weight.
    write_fixture(paolumu_head,{{0,"0 0 0 0 0 0 0 1841 8544 268224 72606 32 "
         "50415395377565110bc6ec630ec47f49588c08d6bb1df0d2d5a39c86ac907577 "
         "2274ce725efea148aca94bc48958ebe81b2bc07e9072a3f42f565d9f1df5d13c 2\n"
         "\"lift\" all 0 10 0\nend\n\"second\" all 2 0 0\nend\n"}});
    assert(MHWI_ReloadEquipmentPreviewChecked(head.generation, 0) == MHWI_PREVIEW_LOADED);
    assert(MHWI_EquipmentAt(MHWI_HEAD, &head));
    assert(MHWI_SetEquipmentKey(head.generation, 0, 1, .25f));
    assert(MHWI_GetEquipmentKeyWeight(head.generation, 0, 1, &value) && value == .25f);
    assert(MHWI_GetEquipmentKeyWeight(head.generation, 0, 0, &value) && value == .6f);
    sample_equipment_weights({});
    assert((frame_records().at({MHWI_HEAD, 0}).weights == std::vector<float>{.6f, .25f}));
    std::cout << "PASS V4 reload: both key weights reach the draw sample\n";
    fs::remove_all(root);
    std::cout << "PASS missing, sharing violation, corrupt record, unattributed file, isolated wrist=0.6\n";
    std::cout << "PASS matching MOD3 and changed ordered position at same path\n";
}
