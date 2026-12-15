// Two body meshes plus an unaffected wrist. Use the same packed geometry as
// the capacity tests and distinct physical record numbers for the siblings.
void wear_requests(const std::string& text, Geometry geometry) {
    const auto file = file_for(0);
    const auto body = model(0);
    const std::string wrist = "pl/f_equip/capacity0_0000/arm/mod/test.mod3";
    const auto arm_file = fs::path(installed_equipment.native/wrist).replace_extension(".mhwishape");
    fs::create_directories(arm_file.parent_path());
    write_fixture(arm_file,{{0,text}});
    installed_equipment.packed.digests[wrist] = "stock";
    installed_equipment.packed.records[{wrist,0}] = geometry;
    geometry.record = 1;
    installed_equipment.packed.records[{body,1}] = geometry;
    const auto sibling = "0 1 1 " + text.substr(6);
    auto replace = [&](const std::string& block) { write_fixture(file,{{0,block},{1,sibling}}); };
    replace(text);
    discover_installed_equipment();
    assert(file_errors.empty() && installed_equipment.previews.size()==7);
    for (const auto& slot : active_weights) assert(slot.requests.capacity()==0);
    MHWI_CharacterSnapshot snapshot{};
    auto refresh = [&] {
        assert(MHWI_GetCharacterSnapshot(&snapshot));
        return snapshot.equipment[MHWI_BODY].generation;
    };
    auto& requests = active_weights[MHWI_BODY].requests;
    auto check_zero = [&] {
        assert(requests.size()==2 && requests[0].mesh==0 && requests[1].mesh==1);
        for (const auto& r : requests) assert(!r.requested && r.values==std::vector<float>(3));
    };
    equip(0x550000,wrist.c_str(),{1},MHWI_ARMS);
    equip(0x600000,body.c_str(),{1,1});
    auto handle = refresh();
    check_zero();
    assert(MHWI_SetEquipmentKey(handle,0,0,.5f));
    const auto target = snapshot.target_id;
    put(fixture_manager+0x48,Entry{0x900000,2,-1,player});
    assert(refresh()!=handle && target!=snapshot.target_id && !MHWI_EquipmentWear(handle));
    check_zero();
    handle=refresh();
    assert(MHWI_SetEquipmentKey(handle,1,0,.5f));
    constexpr Address other_player=0x270000;
    put(other_player,base+0x34a6d18);
    put(other_player+12,uint8_t{2});
    put(other_player+0x12600,Address{0x900000});
    put(other_player+0x126c8,fixture_bridge);
    put(other_player+0x2a0,Address{0x600000});
    auto select_owner = [&](Address owner) {
        put(fixture_manager+0x48,Entry{0x900000,1,-1,owner});
        put(fixture_bridge+0x60,owner);
        put(fixture_bridge+0xf0,owner);
        assert(refresh()!=handle && snapshot.player_address==owner && !MHWI_EquipmentWear(handle));
        check_zero();
        handle=equipment_selection(MHWI_BODY);
    };
    select_owner(other_player);
    assert(MHWI_SetEquipmentKey(handle,0,0,.75f));
    select_owner(player);
    const auto arm = snapshot.equipment[MHWI_ARMS].generation;
    const auto person = snapshot.target_id;
    const DrawTarget a{MHWI_BODY,0}, b{MHWI_BODY,1}, c{MHWI_ARMS,0};
    auto pair = std::make_shared<Pair>(Pair{MHWI_BODY});
    auto other = std::make_shared<Pair>(Pair{MHWI_ARMS});
    Address address=0x600000;
    for (bool lasting : {false,true}) for (int point=0;point<3;++point) {
        handle=refresh();
        const MHWI_EquipmentWrite group[]={{handle,0,0,.5f},{handle,1,0,.25f},{arm,0,0,.75f}};
        sample_equipment_weights({});
        assert(MHWI_SetEquipmentKeys(group,3,nullptr)==MHWI_GROUP_ACCEPTED);
        pending[0]=pair;
        pending[1]=other;
        address+=0x10000;
        equip(address,body.c_str(),{1,1});
        const auto prior = catalogue.generation;
        fail_stage=point ? "wear values" : "wear records";
        skip_hits=point==2 ? 1 : 0;
        persistent=lasting;
        assert(!refresh() && !snapshot.wear[0] && !snapshot.equipment[0].mesh_count);
        fail_stage=nullptr;
        assert(!deny_next && deny_allocations==lasting);
        if (lasting) {
            MHWI_EquipmentInfo info{};
            assert(!MHWI_EquipmentAt(MHWI_BODY,&info) && !MHWI_EquipmentWear(handle));
            assert(!refresh() && !snapshot.wear[0]);
        }
        deny_allocations=false;
        assert(catalogue.generation==prior+1 && !catalogue.records.capacity() && !requests.capacity());
        assert(snapshot.target_id==person && snapshot.equipment[MHWI_ARMS].generation==arm);
        assert(requested_groups.size()==1 && requested_groups.at(c)==TargetSet{c});
        assert(frame_records().size()==1 && frame_records().count(c) && pending.size()==1 && pending.count(1));
        assert(refresh()!=handle && !MHWI_EquipmentWear(handle) && weight(arm)==.75f);
        check_zero();
    }
    handle=refresh();
    assert(MHWI_SetEquipmentKey(handle,0,0,.5f));
    memory.erase(player+0x2a0);
    assert(!refresh() && !requests.capacity() && !MHWI_EquipmentWear(handle));
    equip(address,body.c_str(),{1,1});
    assert(refresh()!=handle && weight(arm)==.75f);
    check_zero();
    equip(address,body.c_str(),{2,1,1});
    handle=refresh();
    uint32_t status{};
    assert(handle && requests.empty() && MHWI_EquipmentMeshStatus(handle,0,&status) &&
           status==MHWI_DATA_BASE_MISMATCH && MHWI_ReloadEquipmentPreviewChecked(handle,0)==MHWI_PREVIEW_REJECTED);
    equip(address,"pl/f_equip/empty/body/mod/test.mod3",{1});
    assert(refresh() && requests.empty() && snapshot.wear[0]);
    std::cout << "PASS wear: installation empty, identity switch, removal, record mismatch, zero matches, "
                 "records/first/last OOM x transient/persistent, isolated revoke and retry\n";

    equip(address,body.c_str(),{1,1});
    handle=refresh();
    const auto wear=snapshot.wear[0];
    auto& preview=installed_equipment.previews.at({body,0});
    const auto prefix=text.substr(0,text.rfind(' ',text.find('\n'))+1);
    const auto reordered=prefix+"3\n\"added\" all 0 1 0\nend\n\"height\" all 0 2 0\nend\n"
                                  u8"\"共同键\" all 0 3 0\nend\n";
    replace(reordered);
    sample_equipment_weights({});
    pending[0]=pair;
    assert(!requests[0].requested);
    assert(paused_reload(handle,"retain weights",[&] {
        const MHWI_EquipmentWrite writes[]={{handle,0,0,.875f},{handle,1,0,.25f}};
        assert(MHWI_SetEquipmentKeys(writes,2,nullptr)==MHWI_GROUP_ACCEPTED);
    })==MHWI_PREVIEW_LOADED);
    float value{};
    assert(!MHWI_GetEquipmentKeyWeight(handle,1,0,&value) && !MHWI_EquipmentWear(handle));
    handle=refresh();
    assert(MHWI_EquipmentWear(handle)==wear && requests[0].requested && !weight(handle));
    assert(MHWI_GetEquipmentKeyWeight(handle,0,2,&value) && value==.875f);
    assert(MHWI_GetEquipmentKeyWeight(handle,1,0,&value) && value==.25f);
    assert(!frame_records().count(a) && frame_records().count(b) && pending.count(0));
    assert(requested_groups.at(a)==TargetSet({a,b}) && requested_groups.at(b)==requested_groups.at(a));

    const auto saved_groups = requested_groups;
    const MHWI_EquipmentWrite rejected[]{{handle,0,2,.125f},{arm,0,0,0}};
    unsigned failed{};
    fail_stage="group preparation"; skip_hits=0; persistent=false;
    assert(MHWI_SetEquipmentKeys(rejected,2,&failed)==MHWI_GROUP_REJECTED && failed==MHWI_EQUIPMENT_SLOTS);
    fail_stage=nullptr;
    assert(requested_groups==saved_groups && weight(arm)==.75f);
    assert(MHWI_GetEquipmentKeyWeight(handle,0,2,&value) && value==.875f);
    assert(requests[0].requested && !frame_records().count(a) && frame_records().count(b));
    std::cout << "PASS group preparation OOM result=0 failed=" << failed << " requests=.875,.75 groups unchanged\n";

    // Make the retired payload alone larger than the room left after workspace.
    std::string large=prefix+"12\n";
    for (int i=0;i<12;++i) large+="\"renamed"+std::to_string(i)+"\" indexed\n0 0 1 0\nend\n";
    replace(large);
    assert(MHWI_ReloadEquipmentPreviewChecked(handle,0)==MHWI_PREVIEW_LOADED);
    handle=refresh();
    assert(requests[0].requested && requests[0].values==std::vector<float>(12));
    assert(MHWI_SetEquipmentKey(handle,0,0,.625f));
    sample_equipment_weights({});
    replace(text);
    const auto resident=budget::ledger.resident;
    const auto revision=preview.revision;
    const auto* data=requests[0].values.data();
    auto retained = [&] {
        assert(refresh()==handle && preview.revision==revision && requests[0].values.data()==data);
        assert(weight(handle)==.625f && requests[0].requested && frame_records().count(a));
        assert(budget::ledger.resident==resident && !budget::ledger.temporary);
    };
    budget::limits.temporary=700*1024;
    assert(paused_reload(handle,"retain weights",[] {})==MHWI_PREVIEW_RETAINED_TOO_LARGE);
    budget::limits={};
    retained();
    // A complete candidate can match the current model source but not the installed base.
    auto& source=installed_equipment.packed.records.at({body,0});
    auto alternate=text;
    const auto hash=alternate.find(source.positions);
    assert(hash!=text.npos);
    std::swap(source.positions[0],source.positions[1]);
    alternate.replace(hash,source.positions.size(),source.positions);
    replace(alternate);
    assert(MHWI_ReloadEquipmentPreviewChecked(handle,0)==MHWI_PREVIEW_RETAINED_BASE_MISMATCH);
    std::swap(source.positions[0],source.positions[1]);
    retained();
    for (int fault=0;fault<4;++fault) {
        for (bool stale : {false,true}) {
            replace(fault==2 ? "invalid\n" : text);
            if (fault==0) budget::limits.temporary=1;
            fail_stage=fault==1 ? "reload model" : fault==3 ? "migration index" : nullptr;
            persistent=false; skip_hits=0;
            const auto result=paused_reload(handle,"reload recheck",[&] {
                fail_stage=nullptr;
                budget::limits={};
                if (stale) {
                    if (fault%2) assert(MHWI_ReloadEquipmentPreviewChecked(handle,1)==MHWI_PREVIEW_LOADED);
                    else select_model(1);
                }
            });
            if (stale) {
                assert(result==MHWI_PREVIEW_REJECTED && !MHWI_EquipmentWear(handle));
                equip(address,body.c_str(),{1,1});
                handle=refresh();
                assert(MHWI_SetEquipmentKey(handle,0,0,.625f));
                sample_equipment_weights({});
                data=requests[0].values.data();
            } else {
                assert(result==(fault==2 ? MHWI_PREVIEW_RETAINED_INVALID : MHWI_PREVIEW_RETAINED_TOO_LARGE));
                retained();
            }
        }
    }
    assert(paused_reload(handle,"retain weights",[&] {
        assert(MHWI_ReloadEquipmentPreviewChecked(handle,1)==MHWI_PREVIEW_LOADED);
    })==MHWI_PREVIEW_REJECTED);
    assert(preview.revision==revision && weight(refresh())==.625f && weight(arm)==.75f);
    // From the final lock acquisition through sample removal and retirement,
    // a fully prepared replacement must not need a single allocation.
    handle=refresh();
    assert(frame_records().count(a));
    deny_publication=true;
    assert(MHWI_ReloadEquipmentPreviewChecked(handle,0)==MHWI_PREVIEW_LOADED);
    assert(deny_allocations && !frame_records().count(a));
    deny_allocations=false;
    deny_publication=false;
    assert(preview.revision==revision+1 && !budget::ledger.temporary);
    std::cout << "PASS reload: latest write and flag, reorder, no surviving keys, retirement refusal, "
                 "final mismatch, workspace/model/read/index failures x current/stale, sibling supersession, allocation-free publication\n";
    reset();
}
