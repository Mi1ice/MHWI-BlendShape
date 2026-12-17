// Two records of one model share this forward shader, live root, CBV and original IB.
namespace fixture {
void forward_draws(const fs::path& shaders, const fs::path& assets, const fs::path& first, const fs::path& second) {
    std::cout<<std::unitbuf;
    const std::vector<Target> targets{load_target(assets,first),load_target(assets,second)};
    auto& model=*targets.front().model;
    assert(targets[1].model==&model && targets[0].g.record==14 && targets[1].g.record==15);
    model.vb.upload(model.raw.data()+model.vb_offset,targets[0].g.vb_bytes);
    model.ib.upload(model.raw.data()+model.ib_offset,targets[0].g.ib_bytes);
    auto bytes=[](fs::path path) {
        std::ifstream file(path,std::ios::binary);
        assert(file);
        return std::vector<unsigned char>{std::istreambuf_iterator<char>(file),{}};
    };
    const auto blob=bytes(shaders/"forward-root.bin");
    assert(sha256(blob.data(),blob.size())=="62edb389ca9b7cbde7215422772275c2d5d2689e4fa2f279749ea94f3b33ec07");
    ComPtr<Root> root;
    assert(SUCCEEDED(create_root(device.Get(),0,blob.data(),blob.size(),IID_PPV_ARGS(&root))));
    assert(metadata<UINT>(root.Get(),model_root_tag)==21u);
    constexpr shader_fixture::InputOffsets offsets{0,28,0,0};
    const auto good=shader_pso(shaders,shader_fixture::demon_forward,offsets,true,InputCase::captured,RootCase::direct,root,21);
    std::vector<std::vector<unsigned char>> half;
    for (auto shape : {first,second}) half.push_back(bytes(shape.replace_extension(".half-vb")));
    auto reference=[&](unsigned i,float weight) {
        const auto& g=targets[i].g;
        assert(half[i].size()==size_t(g.vertices)*g.stride);
        return weight ? half[i].data() : model.raw.data()+model.vb_offset+g.vertex_data_offset_bytes;
    };
    enum class Binding { player, foreign, predicated };
    auto issue=[&](Commands& cmd,const Target& target,const TaggedPass& tag,float expected,bool inspect,
                   Binding binding=Binding::player,Pass pass=Pass::forward) {
        return record(cmd,target,pass,std::vector<float>(target.key_count,expected),false,inspect,true,[&](List* list) {
            set_pipeline(list,tag.pipeline.Get());
            set_root(list,tag.root.Get());
            set_cbv(list,tag.binding,model_constants_base+256*(binding==Binding::foreign ? 7u : target.id.first));
            lists.at(list).dsv=1;
            if (binding==Binding::predicated)
                set_predicate(list,predicate_values.Get(),0,D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
            list->SetGraphicsRootSignature(signature.Get());
            list->SetPipelineState(pso.Get());
        });
    };
    auto both=[&](float a,float b,const char* phase) {
        Commands cmd;
        auto left=issue(cmd,targets[0],good,a,true);
        auto right=issue(cmd,targets[1],good,b,true);
        const auto& candidates=lists.at(cmd.list.Get()).candidates;
        assert(candidates.size()==2 && candidates[0].pass==Pass::forward && candidates[1].pass==Pass::forward);
        for (unsigned i=0;i<2;++i) {
            assert(std::get<1>(candidates[i].key)==model.ib.proof->address+2ull*targets[i].g.first_index);
            assert(std::get<2>(candidates[i].key)==model_constants_base+256*targets[i].id.first);
        }
        assert(candidates[0].key!=candidates[1].key);
        cmd.execute();
        unsigned i=0;
        for (const auto* r : {&left,&right}) {
            assert(r->copied_view);
            if (phase) std::cout<<"GPU S15 "<<targets[i].g.record<<' '<<phase<<" forward";
            r->check(reference(i,i ? b : a),phase!=nullptr);
            ++i;
        }
    };
    next_frame();
    both(0,0,"initial");
    write(targets,{{.5f},{.5f}});
    next_frame();
    // A first grouped request retains zero until both requested draws have supplied proof.
    for (const auto& t : targets) assert(frame_records().at(t.id).weights[0]==0);
    both(0,0,nullptr);
    next_frame();
    for (const auto& t : targets) assert(frame_records().at(t.id).weights[0]==.5f);
    both(.5f,.5f,"half");
    {
        Commands cmd;
        auto single=issue(cmd,targets[0],good,.5f,true);
        assert(lists.at(cmd.list.Get()).candidates.size()==1 && lists.at(cmd.list.Get()).candidates[0].weight);
        cmd.execute();
        single.check(reference(0,.5f));
        std::cout<<"PASS single forward candidate without a partner\n";
    }
    {
        Commands cmd;
        auto duplicate1=issue(cmd,targets[0],good,0,false);
        auto duplicate2=issue(cmd,targets[0],good,0,false);
        auto unique=issue(cmd,targets[1],good,.5f,true);
        const auto& c=lists.at(cmd.list.Get()).candidates;
        assert(c.size()==3 && c[0].weight && c[1].weight && c[0].key==c[1].key && c[1].key!=c[2].key);
        cmd.execute();
        duplicate1.check(reference(0,0));
        duplicate2.check(reference(0,0));
        unique.check(reference(1,.5f));
        std::cout<<"PASS duplicate forward key native twice; other index range deformed in same submit\n";
    }
    auto native=[&](const TaggedPass& tag,Binding binding=Binding::player) {
        Commands cmd;
        auto r=issue(cmd,targets[0],tag,0,false,binding);
        cmd.execute();
        r.check(reference(0,0));
    };
    for (auto kind : {RootCase::wrong_slot,RootCase::table,RootCase::pixel_only,RootCase::wrong_space,RootCase::unobserved}) {
        const auto bad=shader_pso(shaders,shader_fixture::demon_forward,offsets,true,InputCase::captured,kind);
        native(bad);
        native({bad.root,good.pipeline,21});
        native({good.root,bad.pipeline,21});
    }
    native(shader_pso(shaders,shader_fixture::demon_forward,offsets,true,InputCase::offset,RootCase::direct));
    native(good,Binding::foreign);
    native(good,Binding::predicated);
    std::cout<<"PASS invalid or unknown roots on either side, wrong position layout, foreign owner and existing predicate native\n";
    {
        assert(observer_output==INVALID_HANDLE_VALUE);
        const auto& standard=shader_fixture::standard_forward;
        const auto tag=shader_pso(shaders,standard,offsets,true,InputCase::captured,RootCase::direct);
        assert(!metadata<PipelineLog>(tag.pipeline.Get(),pipeline_log_tag));
        Commands cmd;
        auto result=issue(cmd,targets[0],tag,.5f,true);
        cmd.execute();
        result.check(reference(0,.5f));
        const char* path="forward-observer.log";
        observer_output=CreateFileA(path,GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,0,nullptr);
        assert(observer_output!=INVALID_HANDLE_VALUE);
        const auto bad=shader_pso(shaders,standard,offsets,true,InputCase::captured,RootCase::unobserved);
        const TaggedPass missing_root{bad.root,tag.pipeline,21};
        assert(frame%120!=0);
        native(missing_root);
        while (frame%120) next_frame();
        native(missing_root);
        native({tag.root,bad.pipeline,21});
        native({tag.root,pso,21});
        native(shader_pso(shaders,standard,offsets,true,InputCase::offset,RootCase::direct));
        native(tag,Binding::foreign);
        native(tag,Binding::predicated);
        const shader_fixture::Case unsupported{standard.hash,Pass::none,shader_fixture::Family::standard,true,0};
        native(shader_pso(shaders,unsupported,offsets,false,InputCase::captured,RootCase::direct));
        {
            Commands duplicate;
            auto a=issue(duplicate,targets[0],tag,0,false);
            auto b=issue(duplicate,targets[0],tag,0,false);
            duplicate.execute();
            a.check(reference(0,0));
            b.check(reference(0,0));
        }
        {
            std::vector<std::shared_ptr<const unsigned>> held;
            while (auto slot=shape_slots.acquire(fence->GetCompletedValue())) held.push_back(slot);
            native(tag);
        }
        CloseHandle(observer_output.exchange(INVALID_HANDLE_VALUE));
        std::ifstream file(path);
        const std::string logs{std::istreambuf_iterator<char>(file),{}};
        for (auto reason : {"unverified_root","unsupported_position_layout","unsupported_pipeline","pipeline_metadata_missing",
                            "owner_mismatch","ambiguous_draw","weight_slots_exhausted"})
            assert(logs.find(std::string("reason=")+reason)!=logs.npos);
        assert(logs.find("reason=unsupported_pipeline requested=1 vs=819ee0d4a8c60f30 rt=0 dsv=D32_FLOAT(40)")!=logs.npos);
        assert(logs.find("depth_write=1 depth_func=GREATER_EQUAL(7)")!=logs.npos);
        assert(logs.find("draw_skipped frame=121 ")!=logs.npos);
        assert(logs.find("draw_skipped frame=")==logs.find("draw_skipped frame=121 "));
        std::cout<<"PASS standard forward GPU, strict roots, sampled rejection reasons and native fallback\n";
    }
    for (const auto& legacy : {shader_fixture::face_forward,shader_fixture::stocking_forward}) {
        auto tag=shader_pso(shaders,legacy,offsets,false,InputCase::captured,RootCase::direct);
        Commands cmd;
        auto r=issue(cmd,targets[0],tag,.5f,true);
        cmd.execute();
        r.check(reference(0,.5f));
        std::cout<<"PASS legacy forward writes="<<legacy.writes<<" single candidate deformed\n";
    }
    for (bool stale_upload : {false,true}) {
        Commands cmd;
        auto r=issue(cmd,targets[0],good,0,false);
        const auto& c=lists.at(cmd.list.Get()).candidates;
        assert(c.size()==1 && c[0].weight);
        if (stale_upload) model.vb.upload(model.raw.data()+model.vb_offset,targets[0].g.vb_bytes);
        else ++frame;
        cmd.execute();
        if (!stale_upload) --frame;
        r.check(reference(0,0));
    }
    std::cout<<"PASS stale submission frame and replaced vertex upload native\n";
    next_frame();
    const auto s08=std::find_if(std::begin(shader_fixture::pairs),std::end(shader_fixture::pairs),
        [](const auto& pair){return std::string_view(pair.id)=="S08";});
    assert(s08!=std::end(shader_fixture::pairs));
    const auto depth=shader_pso(shaders,*s08,s08->passes[0],InputCase::captured,RootCase::direct);
    const auto color=shader_pso(shaders,*s08,s08->passes[1],InputCase::captured,RootCase::direct);
    const auto standard_depth=shader_pso(shaders,shader_fixture::standard_depth,offsets,false,InputCase::captured,RootCase::direct);
    const auto standard_color=shader_pso(shaders,shader_fixture::standard_color,offsets,false,InputCase::captured,RootCase::direct);
    for (unsigned ordinal : {8u,11u,15u,16u}) {
        Target neighbor{{targets[0].id.first,ordinal},geometry_at(model.raw,ordinal),&model,{},0};
        Commands cmd;
        std::vector<Result> results;
        results.push_back(issue(cmd,neighbor,ordinal<15 ? standard_depth : depth,0,true,Binding::player,Pass::depth));
        results.push_back(issue(cmd,neighbor,ordinal<15 ? standard_color : color,0,true,Binding::player,Pass::color));
        assert(lists.at(cmd.list.Get()).candidates.empty());
        cmd.execute();
        for (const auto& r : results) {
            assert(r.copied_view);
            r.check(model.raw.data()+model.vb_offset+neighbor.g.vertex_data_offset_bytes);
        }
        std::cout<<"PASS unselected record "<<neighbor.g.record<<" native draws="<<results.size()<<'\n';
    }
    auto sliders=[&](float a,float b) {
        write({targets[0]},{{a}});
        write({targets[1]},{{b}});
        next_frame();
    };
    sliders(.5f,0);
    both(.5f,0,nullptr);
    sliders(0,.5f);
    both(0,.5f,nullptr);
    std::cout<<"PASS independent weights 0.5/0 and 0/0.5 in one submit\n";
    sliders(0,0);
    both(0,0,"restored");
}
} // namespace fixture
