// Offline DLL-source host. Fault controls exist only in this translation unit.
#define MHWI_AUTHOR_TEST
#include "equipment_api_host.h"
#include "../src/equipment_startup.inc"
#include <condition_variable>
#include <cstdlib>
#include <malloc.h>
#include <thread>

namespace fs = std::filesystem;
using namespace mhwi::equipment;
namespace budget = mhwi::author;

namespace {
thread_local bool deny_allocations{};
const char* fail_stage{};
int skip_hits{};
bool persistent{};
std::mutex barrier_mutex;
std::condition_variable barrier;
bool paused{}, resume_worker{};
const fs::path* change_file{};
const std::string* replacement{};
bool deny_diagnostic{}, deny_publication{};
thread_local bool measure_geometry{};
thread_local size_t geometry_bytes{}, geometry_peak{};
unsigned reopens{}, change_on_reopen=2;
size_t retired_observations{}, retired_r{}, retired_t{};
void observe_retired(size_t keys, size_t weights) noexcept {
    assert(keys==3 && weights==keys);
    std::lock_guard lock(budget::ledger.mutex);
    retired_r=budget::ledger.resident;
    retired_t=budget::ledger.temporary;
    ++retired_observations;
}
thread_local const char* pause_stage{};
thread_local bool deny_next{};

void inject(const char* stage) {
    if (change_file && !strcmp(stage,"reopen") && ++reopens==change_on_reopen) {
        if (replacement) std::ofstream(*change_file,std::ios::binary) << *replacement;
        else std::ofstream(*change_file,std::ios::app|std::ios::binary) << "\n";
    }
    if (deny_diagnostic && !strcmp(stage,"reload diagnostic")) deny_allocations=true;
    if (deny_publication && !strcmp(stage,"reload recheck")) deny_allocations=true;
    if (pause_stage && !strcmp(stage, pause_stage)) {
        std::unique_lock lock(barrier_mutex);
        paused = true;
        barrier.notify_all();
        barrier.wait(lock, [] { return resume_worker; });
    }
    if (fail_stage && !strcmp(fail_stage, stage) && skip_hits-- == 0) {
        if (!strcmp(stage, "reload model") || !strcmp(stage, "migration index") || !strncmp(stage, "wear ", 5)) {
            deny_next = true;
            deny_allocations = persistent;
            return;
        }
        deny_allocations = persistent;
        throw std::bad_alloc{};
    }
}
void reset() {
    remove_fixture_wears();
    installed_equipment.previews.clear();
    mhwi::draw_geometry.clear();
    file_errors.clear();
    assert(!budget::ledger.resident && !budget::ledger.temporary);
    budget::limits = {};
}
template<class F> void exceeds(F test) {
    bool rejected = false;
    try { test(); } catch (const budget::Limit&) { rejected = true; }
    assert(rejected);
}
void arithmetic() {
    assert(budget::multiply(SIZE_MAX, 1) == SIZE_MAX);
    exceeds([] { budget::multiply(SIZE_MAX, 2); });
    assert(budget::checked(31, 32, "boundary") == 31 && budget::checked(32, 32, "boundary") == 32);
    exceeds([] { budget::checked(33, 32, "boundary"); });
    exceeds([] { budget::checked(UINT64_MAX, ULONG_MAX, "public length"); });
    exceeds([] { budget::checked(UINT64_MAX, INT64_MAX, "stream length"); });
    assert(number("18446744073709551615") == UINT64_MAX);
    budget::limits.resident = 100;
    budget::limits.temporary = 80;
    {
        budget::Charge old, next, concurrent;
        old.add(60, "old");
        old.publish();
        next.add(70, "new");
        concurrent.add(10, "parallel");
        exceeds([&] { concurrent.add(1, "temporary"); });
        next.publish(&old);
        assert(budget::ledger.resident == 70 && budget::ledger.temporary == 70);
        budget::Charge extra;
        extra.add(10, "peak");
        assert(budget::ledger.temporary == 80);
    }
    {
        budget::Charge left, right, excess;
        left.add(60,"R first"); left.publish();
        right.add(40,"R exact"); right.publish();
        excess.add(1,"R excess"); exceeds([&] { excess.publish(); });
        assert(budget::ledger.resident==100 && budget::ledger.temporary==1);
    }
    reset();
}
void text_boundaries() {
    budget::limits.line = 8;
    for (const auto length : {7u,8u,9u}) {
        std::istringstream data(std::string(length, 'x')+"\r\n");
        mhwi::ShapeInput input{data};
        std::string row;
        if (length > 8) exceeds([&] { input.line(row); });
        else assert(input.line(row) && row.size() == length && input.bytes == length+2);
    }
    std::istringstream unterminated(std::string(64,'x'));
    mhwi::ShapeInput no_newline{unterminated};
    std::string row;
    exceeds([&] { no_newline.line(row); });
    assert(no_newline.bytes==9);
    budget::limits.line = 16384;
    budget::limits.name = 4;
    for (const auto length : {3u,4u,5u}) {
        std::istringstream data("\""+std::string(length,'a')+"\" indexed\n0 1 0 0\nend\n");
        if (length == 5) exceeds([&] { mhwi::read_shape_record(data, 7); });
        else assert(mhwi::read_shape_record(data, 7));
    }
    budget::limits.dense = 12*7;
    for (const auto vertices : {6u,7u,8u}) {
        std::istringstream data("\"a\" indexed\n0 1 0 0\nend\n");
        if (vertices == 8) exceeds([&] { mhwi::read_shape_record(data, vertices); });
        else assert(mhwi::read_shape_record(data, vertices));
    }
    budget::limits={};
    std::string rows;
    for (unsigned i=0;i<86;++i) rows+="\"s\" indexed\n0 1 0 0\nend\n";
    std::istringstream stream(rows);
    mhwi::ShapeInput bounded{stream};
    for (unsigned i=0;i<85;++i) assert(mhwi::read_shape_record(bounded,UINT16_MAX));
    exceeds([&] { mhwi::read_shape_record(bounded,UINT16_MAX); });
    reset();
}

std::string model(unsigned index) {
    return "pl/f_equip/capacity"+std::to_string(index)+"_0000/body/mod/test.mod3";
}
fs::path file_for(unsigned index) {
    return (installed_equipment.native/model(index)).parent_path()/"test.mhwishape";
}
void create(const fs::path& root, const std::string& text, const Geometry& geometry, bool reverse) {
    installed_equipment.native = root;
    for (unsigned i = 0; i < 5; ++i) {
        const unsigned j = reverse ? 4-i : i;
        const auto file = file_for(j);
        fs::create_directories(file.parent_path());
        write_fixture(file,{{0,text}});
        installed_equipment.packed.digests[model(j)] = "stock";
        installed_equipment.packed.records[{model(j),0}] = geometry;
    }
}
void bounds(const std::string& text) {
    const auto file = file_for(0);
    for (int offset : {-1,0,1}) {
        budget::limits.file = text.size()+offset;
        auto in = open_shape(file);
        auto index = read_directory_index(in);
        auto parse = [&] { return read_block(in,index.target(0),{installed_equipment.native,&installed_equipment.packed},model(0)); };
        if (offset < 0) exceeds(parse); else assert(parse().keys.size()==3);
        budget::limits.file = 32*budget::mib;
        budget::limits.container = fs::file_size(file)+offset;
        auto read_index = [&] { auto f=open_shape(file); return read_directory_index(f); };
        if (offset < 0) exceeds(read_index); else assert(read_index().blocks.size()==1);
        budget::limits = {};
    }
    {
        std::istringstream shortened(fixture_container({{0,text}}));
        auto index = read_directory_index(shortened);
        shortened.str(shortened.str().substr(0,shortened.str().size()-1));
        bool unreadable=false;
        try { read_block(shortened,index.target(0),{installed_equipment.native,&installed_equipment.packed},model(0)); }
        catch (const std::runtime_error& e) { unreadable=!strcmp(e.what(),"cannot read V4 block"); }
        assert(unreadable);
    }
    const auto mod = installed_equipment.native/"test-model";
    std::ofstream(mod,std::ios::binary) << "12345678";
    for (int limit : {7,8,9}) {
        budget::limits.model = limit;
        if (limit == 7) exceeds([&] { read_model(installed_equipment.native, "test-model"); });
        else assert(read_model(installed_equipment.native, "test-model").size()==8);
    }
    budget::limits = {};
    for (int limit : {2,3,4}) {
        budget::limits.keys = limit;
        auto input = open_shape(file);
        auto index = read_directory_index(input);
        auto parse = [&] { return read_block(input,index.target(0),{installed_equipment.native,&installed_equipment.packed},model(0)); };
        if (limit == 2) exceeds(parse);
        else assert(parse().keys.size()==3);
    }
    reset();
}

uint64_t select_model(unsigned index) {
    equip(0x900000+index*0x10000, model(index).c_str(), {1}, MHWI_BODY);
    MHWI_EquipmentInfo info{};
    assert(MHWI_EquipmentAt(MHWI_BODY, &info));
    return info.generation;
}
float weight(uint64_t handle) {
    float out{};
    assert(MHWI_GetEquipmentKeyWeight(handle,0,0,&out));
    return out;
}
void admission(const std::string& text) {
    budget::limits.temporary = 500*1024;
    budget::limits.resident = 1024*1024;
    discover_installed_equipment();
    assert(installed_equipment.previews.size()==5 && file_errors.empty());
    const size_t total = budget::ledger.resident;
    assert(total > budget::limits.temporary && total < budget::limits.resident);
    assert(budget::ledger.temporary == 0);
    std::cout << "PASS resident>T R=" << total << " R/T/total high=" << budget::ledger.high_resident
              << "/" << budget::ledger.high_temporary << "/" << budget::ledger.high_total << "\n";
    reset();
    budget::limits.resident = total*3/4;
    discover_installed_equipment();
    assert(installed_equipment.previews.size()==3 && file_errors.size()==2);
    for (unsigned i=0;i<5;++i) assert(installed_equipment.previews.count({model(i),0})==(i<3));
    for (const auto& error:file_errors) assert(error.status==MHWI_DATA_INVALID && error.stage);
    reset();
    const auto file=file_for(4);
    auto header=text.substr(0,text.find('\n'));
    header=header.substr(0,header.rfind(' '))+" 1\n";
    write_fixture(file,{{0,header + "\"small\" all 0 0 0\nend\n"}});
    budget::limits.resident=total*3/4;
    discover_installed_equipment();
    assert(installed_equipment.previews.size()==4 && file_errors.size()==1);
    assert(!installed_equipment.previews.count({model(3),0}) && installed_equipment.previews.count({model(4),0}));
    reset();
    write_fixture(file,{{0,text}});
}

void same_directory(const fs::path& root, const std::string& text, const Geometry& geometry) {
    installed_equipment.native=root;
    auto first=file_for(0);
    auto second=file_for(1);
    for (const auto& file : {first,second}) fs::create_directories(file.parent_path());
    write_fixture(first,{{0,text}});
    const auto& sibling=second;
    auto data=text;
    const auto ordinal=data.find("0 0 ");
    assert(ordinal!=data.npos);
    data[ordinal+2]='1';
    write_fixture(sibling,{{0,text},{1,data}});
    installed_equipment.packed.records[{model(1),1}]=geometry;

    discover_installed_equipment();
    assert(installed_equipment.previews.size()==3 && file_errors.empty());
    const size_t three=budget::ledger.resident;
    reset();
    // The first directory fits, plus one of two targets in the second.
    budget::limits.resident=three*4/5;
    fail_stage="register geometry"; skip_hits=1; persistent=false;
    discover_installed_equipment();
    fail_stage=nullptr;
    assert(installed_equipment.previews.size()==2 && mhwi::draw_geometry.size()==2);
    assert(installed_equipment.previews.count({model(0),0}) && installed_equipment.previews.count({model(1),1}));
    assert(file_errors.size()==1 && file_errors.front().status==MHWI_DATA_UNREADABLE);
    reset();

    // Alter the final file after directory validation, retaining a healthy prior directory.
    change_file=&sibling; reopens=0;
    discover_installed_equipment();
    change_file=nullptr;
    assert(reopens==2 && installed_equipment.previews.size()==1 && mhwi::draw_geometry.size()==1);
    assert(missing_mesh_status(file_errors,{model(1),0})==MHWI_DATA_INVALID);
    assert(installed_equipment.previews.at({model(0),0}).record_draw==0 && !file_errors.empty());
    reset();
    std::string oversized=fixture_container({{0,text},{1,data}});
    oversized.resize(budget::limits.container+1,'\n');
    for (int cycle=0;cycle<3;++cycle) {
        write_fixture(sibling,{{0,text},{1,data}});
        change_file=&sibling; reopens=0; replacement=&oversized;
        discover_installed_equipment();
        change_file=nullptr; replacement=nullptr;
        for (bool stable : {false,true}) {
            if (stable) discover_installed_equipment();
            assert(installed_equipment.previews.size()==1 && mhwi::draw_geometry.size()==1);
            assert(installed_equipment.previews.at({model(0),0}).record_draw==0);
            assert(missing_mesh_status(file_errors,{model(1),0})==MHWI_DATA_INVALID);
            assert(!budget::ledger.temporary);
            reset();
        }
        write_fixture(sibling,{{0,text},{1,data}});
        discover_installed_equipment();
        assert(installed_equipment.previews.size()==3 && budget::ledger.resident==three);
        reset();
    }
    // Publish one container in directory two, then mutate the next. Its earlier registration
    // must be undone, while the ID from the already completed directory remains stable.
    const auto earlier = second.parent_path()/"aaa.mhwishape";
    const auto earlier_model = model(1).substr(0,model(1).rfind('/')+1)+"aaa.mod3";
    installed_equipment.packed.digests[earlier_model]="stock";
    installed_equipment.packed.records[{earlier_model,0}]=geometry;
    write_fixture(earlier,{{0,text}});
    change_file=&second; change_on_reopen=3; reopens=0;
    discover_installed_equipment();
    change_file=nullptr; change_on_reopen=2;
    assert(reopens==3 && installed_equipment.previews.size()==1 && mhwi::draw_geometry.size()==1);
    assert(installed_equipment.previews.at({model(0),0}).record_draw==0 && !file_errors.empty());
    reset();
    const auto unit=registration_bytes(first,model(0));
    measure_geometry=true;
    for (int cycle=0;cycle<4;++cycle) {
        for (int i=0;i<48;++i) mhwi::draw_geometry.push_back(geometry);
        assert(geometry_bytes<=48*unit);
        while (mhwi::draw_geometry.size()) mhwi::draw_geometry.pop_back();
        assert(geometry_bytes==0);
    }
    measure_geometry=false;
    std::cout << "PASS changed and stable oversize scans: one healthy record ID 0; 3 rollback/readmission cycles; "
              << "48 geometry nodes peak heap=" << geometry_peak << " returned=" << geometry_bytes << "\n";
    std::cout << "PASS same-directory admission after registration failure; changed-directory rollback\n";
}

template<class During>
int paused_reload(uint64_t handle, const char* point, During during) {
    paused=false; resume_worker=false;
    int result{};
    bool finished=false;
    std::thread worker([&] {
        pause_stage=point;
        result=MHWI_ReloadEquipmentPreviewChecked(handle,0);
        std::lock_guard lock(barrier_mutex);
        finished=true;
        barrier.notify_all();
    });
    {
        std::unique_lock lock(barrier_mutex);
        barrier.wait(lock, [&] { return paused || finished; });
        assert(paused);
    }
    during();
    {
        std::lock_guard lock(barrier_mutex);
        resume_worker=true;
    }
    barrier.notify_all();
    worker.join();
    assert(!budget::ledger.temporary);
    return result;
}

#include "wear_requests.inc"

void reload_failures() {
    discover_installed_equipment();
    auto handle = select_model(0);
    const auto wear = MHWI_EquipmentWear(handle);
    assert(MHWI_SetEquipmentKey(handle,0,0,.625f));
    auto& preview = installed_equipment.previews.at({model(0),0});
    auto* bytes = preview.data.keys[0].by_vertex.data();
    const auto baseline = budget::ledger.resident;
    for (bool lasting : {false,true}) for (const auto* stage : {"indexed","retain weights"}) {
        fail_stage=stage; skip_hits=0; persistent=lasting;
        const int result=MHWI_ReloadEquipmentPreviewChecked(handle,0);
        deny_allocations=false; fail_stage=nullptr;
        assert(result==MHWI_PREVIEW_RETAINED_TOO_LARGE && !preview.revision);
        assert(preview.data.keys[0].by_vertex.data()==bytes && weight(handle)==.625f);
        assert(MHWI_EquipmentWear(handle)==wear && budget::ledger.resident==baseline && !budget::ledger.temporary);
    }
    for (unsigned mode=0;mode<3;++mode) {
        if (mode==0) budget::limits.dense=12;
        if (mode==1) budget::limits.temporary=4096;
        if (mode==2) budget::limits.resident=baseline-1;
        assert(MHWI_ReloadEquipmentPreviewChecked(handle,0)==MHWI_PREVIEW_RETAINED_TOO_LARGE);
        assert(!preview.revision && active_weights[MHWI_BODY].requests.at(0).requested && preview.data.keys[0].by_vertex.data()==bytes);
        assert(weight(handle)==.625f && MHWI_EquipmentWear(handle)==wear);
        assert(budget::ledger.resident==baseline && !budget::ledger.temporary);
        budget::limits={};
    }
    fail_stage="group preparation"; skip_hits=0; persistent=true;
    assert(!MHWI_SetEquipmentKey(handle,0,0,1));
    deny_allocations=false; fail_stage=nullptr;
    assert(weight(handle)==.625f && active_weights[MHWI_BODY].requests.at(0).requested);
    // Exercise every public entry while this thread's CRT new keeps failing.
    MHWI_EquipmentInfo info{};
    char name[256]{};
    uint32_t count{}, status{}, failed{};
    float value{};
    const MHWI_EquipmentWrite write{handle,0,0,1.f};
    deny_allocations=true;
    assert(MHWI_EquipmentAt(MHWI_BODY,&info) && info.generation==handle);
    assert(MHWI_EquipmentWear(handle)==wear && MHWI_EquipmentMesh(handle,0,&count) && count==3);
    assert(MHWI_EquipmentMeshStatus(handle,0,&status) && status==MHWI_DATA_LOADED);
    assert(!MHWI_EquipmentFileError(0,&status,nullptr,0));
    assert(MHWI_EquipmentKeyName(handle,0,0,name,sizeof(name))>1);
    assert(MHWI_GetEquipmentKeyWeight(handle,0,0,&value) && value==.625f);
    assert(MHWI_SetEquipmentKeys(&write,1,&failed)==MHWI_GROUP_REJECTED && failed==MHWI_EQUIPMENT_SLOTS);
    assert(!MHWI_SetEquipmentKey(handle,0,0,1.f));
    assert(MHWI_ReloadEquipmentPreviewChecked(handle,0)==MHWI_PREVIEW_RETAINED_TOO_LARGE);
    deny_allocations=false;
    assert(!preview.revision && weight(handle)==.625f);
    budget::observe_retired=observe_retired;
    retired_observations=0;
    auto overlap = [&](bool supersede, bool change_wear) {
        const auto result=paused_reload(handle,"retain weights",[&] {
            assert(budget::ledger.temporary && budget::ledger.resident==baseline);
            if (supersede) assert(MHWI_ReloadEquipmentPreviewChecked(handle,0)==MHWI_PREVIEW_LOADED);
            else if (change_wear) select_model(1);
            else assert(MHWI_SetEquipmentKey(handle,0,0,.875f));
        });
        assert(result==(supersede||change_wear ? MHWI_PREVIEW_REJECTED : MHWI_PREVIEW_LOADED));
        assert(!budget::ledger.temporary);
    };
    overlap(false,false);
    const auto current=select_model(0);
    assert(current!=handle && MHWI_EquipmentWear(current)==wear && weight(current)==.875f && preview.revision==1);
    handle=current;
    overlap(true,false);
    handle=select_model(0);
    assert(MHWI_EquipmentWear(handle)==wear && weight(handle)==.875f && preview.revision==2);
    overlap(false,true);
    assert(!MHWI_EquipmentWear(handle) && preview.revision==2);
    budget::observe_retired=nullptr;
    assert(retired_observations==2 && retired_r==baseline && retired_t>=3*4748*12);
    std::cout << "PASS commit with live retired payload R=" << retired_r << " T=" << retired_t
              << " final T=" << budget::ledger.temporary << "\n";
    reset();
}
void accepted(const fs::path& packed_path, const fs::path& root) {
    std::ifstream packed(packed_path);
    installed_equipment.packed.read(packed);
    installed_equipment.native=root;
    discover_installed_equipment();
    assert(file_errors.empty());
    init_player();
    Address address=0x900000;
    for (const auto& [id,preview]:installed_equipment.previews) {
        auto part=static_cast<unsigned>(std::find(std::begin(part_names),std::end(part_names),preview.data.slot)-std::begin(part_names));
        assert(part<MHWI_EQUIPMENT_SLOTS);
        const auto& g=preview.data.geometry;
        std::vector<uint16_t> masks(g.record+1,2);
        for (unsigned j=0;j<id.second;++j) masks[j]=1;
        masks[g.record]=1;
        equip(address,id.first.c_str(),masks,part);
        address+=0x10000;
        MHWI_EquipmentInfo info{};
        uint32_t keys{};
        assert(MHWI_EquipmentAt(part,&info) && MHWI_EquipmentMesh(info.generation,id.second,&keys));
        assert(keys && keys==preview.data.keys.size());
        size_t dense=0;
        for (uint32_t k=0;k<keys;++k) {
            const auto& key=preview.data.keys[k];
            std::vector<char> name(key.name.size()+1);
            assert(MHWI_EquipmentKeyName(info.generation,id.second,k,name.data(),static_cast<uint32_t>(name.size()))==name.size());
            assert(name.data()==key.name);
            dense+=key.by_vertex.size()*sizeof(key.offset);
        }
        assert(MHWI_SetEquipmentKey(info.generation,id.second,0,.5f));
        assert(MHWI_ReloadEquipmentPreviewChecked(info.generation,id.second)==MHWI_PREVIEW_LOADED);
        float value{};
        assert(MHWI_EquipmentAt(part,&info) && MHWI_GetEquipmentKeyWeight(info.generation,id.second,0,&value) && value==.5f);
        std::cout << id.first << " LOD0/" << id.second << " keys=" << keys << " dense=" << dense << "\n";
    }
    std::cout << "accepted=" << installed_equipment.previews.size() << " high_R=" << budget::ledger.high_resident
              << " high_T=" << budget::ledger.high_temporary << " high_total=" << budget::ledger.high_total << "\n";
}
void registration() {
    for (const char* point : {"claim","indexed","register geometry"}) for (bool lasting : {false,true}) {
        fail_stage=point;
        // Each file is parsed twice, with three indexed keys per parse.
        skip_hits=!strcmp(point,"indexed") ? 6 : 1;
        persistent=lasting;
        discover_installed_equipment();
        deny_allocations=false; fail_stage=nullptr;
        assert(!file_errors.empty() && installed_equipment.previews.count({model(0),0}));
        assert(installed_equipment.previews.size()==mhwi::draw_geometry.size());
        assert(!installed_equipment.previews.count({model(1),0}));
        assert(MHWI_SetEquipmentKey(select_model(0),0,0,.5f));
        for (const auto& entry:installed_equipment.previews)
            assert(same_geometry(entry.second.data.geometry,*std::next(mhwi::draw_geometry.begin(),entry.second.record_draw)));
        reset();
    }
}
void pairing_failures(const fs::path& stock, const std::string& text) {
    const std::string stock_model="pl/f_equip/pl001_0000/body/mod/f_body001_0000.mod3";
    const auto valid_model=(stock/stock_model);
    assert(fs::is_regular_file(valid_model));
    const fs::path folder=file_for(1).parent_path();
    const fs::path matching=folder/"test.mod3";
    fs::copy_file(valid_model,matching,fs::copy_options::overwrite_existing);
    // A valid packed match already exists. The loose candidate cannot be ignored.
    budget::limits.model=1;
    discover_installed_equipment();
    assert(installed_equipment.previews.size()==4 && file_errors.size()==1);
    assert(file_errors.front().status==MHWI_DATA_INVALID);
    reset();
    for (const char* point : {"model","positions"}) {
        fail_stage=point; skip_hits=0; persistent=false;
        discover_installed_equipment();
        fail_stage=nullptr;
        assert(installed_equipment.previews.size()==4 && file_errors.size()==1);
        assert(file_errors.front().status==MHWI_DATA_UNREADABLE);
        reset();
    }
    fs::remove(matching);
    const auto file=file_for(1);
    std::ofstream(file,std::ios::binary) << "broken\n";
    for (bool lasting : {false,true}) {
        fail_stage="error registration"; skip_hits=0; persistent=lasting;
        discover_installed_equipment();
        deny_allocations=false; fail_stage=nullptr;
        bool found=false;
        for (const auto& error:file_errors)
            if (fs::u8path(error.path)==file && error.status==MHWI_DATA_UNREADABLE) found=true;
        assert(found && installed_equipment.previews.count({model(0),0}));
        reset();
    }
    write_fixture(file,{{0,text}});
}
void catalogue_diagnostics(const std::string& text, bool enabled) {
    const auto file=file_for(1);
    const auto header=text.substr(0,text.find('\n'));
    const auto prefix=model(1)+" LOD0/0: duplicate key ";
    const auto path=installed_equipment.native/"catalogue-utf8.log";
    const auto previous=observer_output.exchange(INVALID_HANDLE_VALUE);
    if (enabled) {
        observer_output=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,0,nullptr);
        assert(observer_output!=INVALID_HANDLE_VALUE);
    }
    unsigned lines=0;
    for (std::string ch : {u8"é",u8"形",u8"😀"}) {
        for (size_t split=1; split<ch.size(); ++split) {
            std::string name((255-prefix.size()-split)%ch.size(),'x');
            while (name.size()<350) name+=ch;
            const auto key="\""+name+"\" all 1 0 0\nend\n";
            write_fixture(file,{{0,header.substr(0,header.rfind(' ')) + " 2\n" + key + key}});
            discover_installed_equipment();
            assert(file_errors.size()==1 && installed_equipment.previews.size()==4);
            const auto& error=file_errors.front();
            assert(error.status==MHWI_DATA_INVALID && error.reason.size()==255-split && error.reason.rfind(prefix,0)==0);
            assert(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,error.reason.c_str(),-1,nullptr,0)>0);
            uint32_t status{};
            char short_path='?';
            std::vector<char> full(error.path.size()+1);
            deny_allocations=true;
            assert(MHWI_EquipmentFileError(0,&status,&short_path,1)==full.size() && short_path=='?');
            assert(MHWI_EquipmentFileError(0,&status,full.data(),static_cast<unsigned>(full.size()))==full.size());
            deny_allocations=false;
            assert(status==MHWI_DATA_INVALID && fs::equivalent(fs::u8path(full.data()),file));
            ++lines;
            reset();
        }
    }
    if (enabled) {
        CloseHandle(observer_output.exchange(INVALID_HANDLE_VALUE));
        std::ifstream input(path,std::ios::binary);
        std::string row;
        unsigned actual=0;
        while (std::getline(input,row)) {
            assert(row.find("stage=format file_id=")!=row.npos && row.find("test.mhwishape")!=row.npos);
            assert(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,row.c_str(),-1,nullptr,0)>0);
            ++actual;
        }
        assert(actual==lines);
    }
    observer_output=previous;
    write_fixture(file,{{0,text}});
    discover_installed_equipment();
    const auto handle=select_model(1);
    assert(MHWI_SetEquipmentKey(handle,0,0,.625f));
    const auto resident=budget::ledger.resident;
    auto mismatch=text;
    const auto hash=mismatch.find(installed_equipment.packed.records.at({model(1),0}).positions);
    assert(hash!=mismatch.npos);
    mismatch[hash]=mismatch[hash]=='a' ? 'b' : 'a';
    for (int expected : {MHWI_PREVIEW_RETAINED_INVALID,MHWI_PREVIEW_RETAINED_BASE_MISMATCH,MHWI_PREVIEW_RETAINED_UNREADABLE}) {
        write_fixture(file,{{0,expected==MHWI_PREVIEW_RETAINED_INVALID ? header+"\ninvalid body\n" : mismatch}});
        auto& records=installed_equipment.packed.records;
        decltype(installed_equipment.packed.records)::node_type missing;
        if (expected==MHWI_PREVIEW_RETAINED_UNREADABLE) missing=records.extract({model(1),0});
        deny_diagnostic=true;
        const int result=MHWI_ReloadEquipmentPreviewChecked(handle,0);
        assert(deny_allocations);
        deny_allocations=false; deny_diagnostic=false;
        if (!missing.empty()) records.insert(std::move(missing));
        assert(result==expected && weight(handle)==.625f);
        assert(budget::ledger.resident==resident && !budget::ledger.temporary);
    }
    write_fixture(file,{{0,text}});
    assert(MHWI_ReloadEquipmentPreviewChecked(handle,0)==MHWI_PREVIEW_LOADED);
    reset();
    std::cout << "PASS startup UTF-8: 2/3/4-byte splits, full path; persistent OOM retained-invalid/retry\n";
}

void logging(const fs::path& path) {
    auto file=CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ,nullptr,CREATE_ALWAYS,0,nullptr);
    assert(file!=INVALID_HANDLE_VALUE);
    observer_output=file;
    for (size_t n : {510u,511u,512u,513u,4096u}) {
        std::string text(n-1,'x');
        log("%s\n",text.c_str());
    }
    std::string path1(2048,'a'), path2(2048,'b');
    path1+="/name.mhwishape"; path2+="/name.mhwishape";
    std::string reason;
    for (unsigned i=0;i<900;++i) reason+="形";
    deny_allocations=true;
    log_author("reload", path1.c_str(), "allocation unavailable");
    log_author("validation", path1.c_str(), reason.c_str());
    log_author("validation", path2.c_str(), reason.c_str());
    deny_allocations=false;
    observer_output=INVALID_HANDLE_VALUE;
    CloseHandle(file);
    observer_output=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    assert(observer_output!=INVALID_HANDLE_VALUE);
    deny_allocations=true;
    log_author("write failure", "read-only handle", "allocation unavailable");
    deny_allocations=false;
    CloseHandle(observer_output);
    observer_output=INVALID_HANDLE_VALUE;
    std::ifstream input(path,std::ios::binary);
    std::string row;
    for (size_t n : {510u,511u,512u,513u,4096u}) {
        assert(std::getline(input,row) && row.size()+1==(std::min)(n,size_t(511)));
        if (n>511) assert(row.substr(row.size()-3)=="...");
    }
    assert(std::getline(input,row) && row.find("stage=reload file_id=")!=row.npos &&
           row.find("name.mhwishape")!=row.npos && row.find("allocation unavailable")!=row.npos);
    std::string first;
    assert(std::getline(input,first) && std::getline(input,row) && first!=row);
    for (const auto* line : {&first,&row}) {
        assert(line->find("stage=validation")!=line->npos && line->find("name.mhwishape")!=line->npos);
        assert(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,line->c_str(),-1,nullptr,0)>0);
    }
}
}

void* operator new(size_t bytes) {
    if (std::exchange(deny_next,false)) throw std::bad_alloc{};
    if (!deny_allocations) if (void* p=std::malloc(bytes ? bytes : 1)) {
        if (measure_geometry) {
            geometry_bytes+=_msize(p);
            geometry_peak=(std::max)(geometry_peak,geometry_bytes);
        }
        return p;
    }
    throw std::bad_alloc{};
}
void operator delete(void* p) noexcept {
    if (measure_geometry && p) geometry_bytes-=_msize(p);
    std::free(p);
}
void operator delete(void* p, size_t) noexcept { ::operator delete(p); }

int wmain(int argc, wchar_t** argv) {
    if (argc==3 && std::wstring_view(argv[1])==L"--unusable-index") {
        const auto module=LoadLibraryExW(argv[2],nullptr,LOAD_LIBRARY_AS_DATAFILE);
        assert(module && FindResourceW(module,MAKEINTRESOURCEW(105),MAKEINTRESOURCEW(10)));
        equipment_reader_ready=false;
        runtime_ready=false;
        assert(!load_equipment_files(module) && !equipment_reader_ready && !runtime_ready);
        assert(installed_equipment.packed.records.empty() && installed_equipment.packed.digests.empty());
        FreeLibrary(module);
        std::cout << "PASS invalid RCDATA 105: no partial packed index, reader/writer closed\n";
        return 0;
    }
    assert(argc==4 || argc==6);
    if (std::wstring_view(argv[1])==L"--accepted") {
        accepted(argv[2],argv[3]);
        return 0;
    }
    budget::inject=inject;
    equipment_reader_ready.store(false);
    runtime_ready.store(false);
    assert(!FindResourceW(nullptr,MAKEINTRESOURCEW(105),MAKEINTRESOURCEW(10)));
    assert(!load_equipment_files(nullptr) && !equipment_reader_ready && !runtime_ready);
    std::cout << "PASS missing RCDATA 105 loaded=0 reader=0 writer=0\n";
    for (bool lasting : {false,true}) {
        fail_stage="stock index"; skip_hits=0; persistent=lasting;
        assert(!load_equipment_files(nullptr));
        deny_allocations=false; fail_stage=nullptr;
        assert(!equipment_reader_ready && !runtime_ready);
        MHWI_EquipmentInfo info{};
        assert(!MHWI_EquipmentAt(MHWI_BODY,&info));
    }
    std::cout << "PASS stock index allocation failure keeps reader and writer closed\n";
    equipment_reader_ready.store(true);
    runtime_ready.store(true);
    arithmetic();
    text_boundaries();
    std::ifstream packed(argv[1]);
    installed_equipment.packed.read(packed);
    const auto text=fixture_blocks(argv[2]).at(0);
    assert(!text.empty());
    const auto header_end=text.find('\n');
    std::istringstream header(text.substr(0,header_end));
    std::vector<std::string> fields{std::istream_iterator<std::string>(header),{}};
    auto geometry=declared_geometry(fields.begin());
    init_player();
    for (bool reverse : {false,true}) {
        create(fs::path(argv[3])/(reverse ? "reverse" : "forward"),text,geometry,reverse);
        bounds(text);
        admission(text);
    }
    assert(argc==6);
    same_directory(fs::path(argv[3])/"scoped",text,geometry);
    installed_equipment.native=fs::path(argv[3])/"reverse";
    logging(fs::path(argv[3])/"lengths.log");
    {
        const std::wstring_view mode=argv[5];
        assert(mode==L"on" || mode==L"off");
        const bool enabled=mode==L"on";
        HANDLE file=INVALID_HANDLE_VALUE;
        if (enabled) {
            file=CreateFileW((fs::path(argv[3])/"failure.log").c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,0,nullptr);
            assert(file!=INVALID_HANDLE_VALUE);
        }
        observer_output=file;
        catalogue_diagnostics(text,enabled);
        registration();
        pairing_failures(argv[4],text);
        reload_failures();
        wear_requests(text,geometry);
        observer_output=INVALID_HANDLE_VALUE;
        if (enabled) CloseHandle(file);
    }
    std::cout << "PASS capacity boundaries, path order, registration rollback, persistent OOM, log lengths and concurrent weights\n";
}
