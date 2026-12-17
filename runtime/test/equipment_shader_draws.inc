// Included by the WARP stream-output fixture. The production observers create all PSO and root tags.
namespace fixture {
using shader_fixture::Pass;
enum class RootCase { direct, wrong_slot, table, pixel_only, wrong_space, unobserved };
enum class InputCase { captured, append, semantic, index, slot, format, instance, offset };

ComPtr<Root> shader_root(RootCase kind, UINT model_slot) {
    // The captured slot-12 depth root has seven parameters per stage; the slot-21 root has sixteen.
    const UINT per_stage=model_slot==12 && kind!=RootCase::wrong_slot ? 7u : 16u;
    D3D12_DESCRIPTOR_RANGE resources[] = {
        {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,per_stage==7 ? 3u : 32u,0,0,D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND},
        {D3D12_DESCRIPTOR_RANGE_TYPE_UAV,9,0,0,D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND},
        {D3D12_DESCRIPTOR_RANGE_TYPE_CBV,1,3,0,D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND}
    };
    D3D12_DESCRIPTOR_RANGE samplers{D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,16,0,0,D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND};
    D3D12_ROOT_PARAMETER params[32]{};
    for (UINT stage=0; stage<2; ++stage) {
        auto* p=params+per_stage*stage;
        for (UINT i=0; i<per_stage; ++i)
            p[i].ShaderVisibility=stage ? D3D12_SHADER_VISIBILITY_VERTEX : D3D12_SHADER_VISIBILITY_PIXEL;
        p[0].ParameterType=p[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        p[0].DescriptorTable={per_stage==7 ? 1u : 2u,resources};
        p[1].DescriptorTable={1,&samplers};
        for (UINT i=2; i<per_stage; ++i) {
            p[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
            p[i].Descriptor={i-2,0};
        }
    }
    if (model_slot==5) std::swap(params[5],params[21]);
    if (kind==RootCase::wrong_slot && model_slot==21) std::swap(params[21],params[12]);
    D3D12_DESCRIPTOR_RANGE depth_table[] = {resources[0],resources[2]};
    if (kind==RootCase::table || kind==RootCase::pixel_only) {
        params[model_slot].Descriptor.ShaderRegister=15;
        if (kind==RootCase::table)
            params[per_stage].DescriptorTable=per_stage==7 ? D3D12_ROOT_DESCRIPTOR_TABLE{2,depth_table} :
                                                             D3D12_ROOT_DESCRIPTOR_TABLE{3,resources};
    }
    if (kind==RootCase::wrong_space) params[model_slot].Descriptor.RegisterSpace=1;
    D3D12_ROOT_SIGNATURE_DESC desc{2*per_stage,params,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    // A distinct serialized root avoids D3D12 interning it with a previously observed object.
    if (kind==RootCase::unobserved) desc.Flags |= D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS;
    ComPtr<ID3DBlob> blob;
    ComPtr<Root> root;
    assert(SUCCEEDED(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr)));
    if (kind==RootCase::unobserved)
        assert(SUCCEEDED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root))));
    else
        assert(SUCCEEDED(create_root(device.Get(),0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root))));
    const UINT wrong_slot=model_slot==12 ? 21u : 12u;
    const UINT expected=kind==RootCase::direct ? model_slot : kind==RootCase::wrong_slot ? wrong_slot : UINT_MAX;
    assert(metadata<UINT>(root.Get(),model_root_tag).value_or(UINT_MAX)==expected);
    return root;
}

struct TaggedPass {
    ComPtr<Root> root;
    ComPtr<Pipeline> pipeline;
    UINT binding;
};

TaggedPass shader_pso(const fs::path& dir, const shader_fixture::Case& c, shader_fixture::InputOffsets offsets,
                      bool strict, InputCase input, RootCase root_case, ComPtr<Root> root={}, UINT early_slot=UINT_MAX) {
    const bool legacy5=c.family==shader_fixture::Family::equipment_depth_slot5;
    const bool depth12=c.pass==Pass::depth && c.family==shader_fixture::Family::leg;
    const UINT slot=legacy5 ? 5u : depth12 ? 12u : 21u;
    const bool early=root!=nullptr;
    if (!early) root=shader_root(root_case,slot);
    auto bytes=shader_fixture::read_shader(dir,c.hash);
    auto desc=shader_fixture::descriptor(c,bytes);
    D3D12_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0},{"NORMAL",0,DXGI_FORMAT_R8G8B8A8_SNORM,0,12},
        {"TANGENT",0,DXGI_FORMAT_R8G8B8A8_SNORM,0,16},{"UV_PRIMARY",0,DXGI_FORMAT_R16G16_FLOAT,0,20},
        {"UV_SECONDARY",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,0},{"WEIGHT",0,DXGI_FORMAT_R10G10B10A2_UNORM,0,24},
        {"WEIGHT",1,DXGI_FORMAT_R8G8B8A8_UNORM,0,offsets.weight1},{"JOINT",0,DXGI_FORMAT_R8G8B8A8_UINT,0,offsets.joint0},
        {"JOINT",1,DXGI_FORMAT_R8G8B8A8_UINT,0,offsets.joint1},{"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,offsets.color},
        {"POSITIONPF",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,0},{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0}
    };
    desc.InputLayout={elements,11};
    switch (input) {
    case InputCase::captured: break;
    case InputCase::append: elements[0].AlignedByteOffset=D3D12_APPEND_ALIGNED_ELEMENT; break;
    case InputCase::semantic: std::swap(elements[0],elements[1]); break;
    case InputCase::index: elements[0].SemanticIndex=1; ++desc.InputLayout.NumElements; break;
    case InputCase::slot: elements[0].InputSlot=1; break;
    case InputCase::format: elements[0].Format=DXGI_FORMAT_R32G32_FLOAT; break;
    case InputCase::instance:
        // All elements of a D3D12 slot need the same classification.
        for (auto& e : elements) {
            e.InputSlotClass=D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA;
            e.InstanceDataStepRate=1;
        }
        break;
    case InputCase::offset: elements[0].AlignedByteOffset=4; break;
    }
    desc.pRootSignature=root.Get();
    desc.SampleDesc.Count=1;
    desc.SampleMask=UINT_MAX;
    desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    const DXGI_FORMAT formats[]={DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_R8G8B8A8_UNORM,
        DXGI_FORMAT_R10G10B10A2_UNORM,DXGI_FORMAT_R11G11B10_FLOAT,DXGI_FORMAT_R32_UINT,DXGI_FORMAT_R8G8_SNORM};
    if (c.pass==Pass::color) std::copy(std::begin(formats),std::end(formats),desc.RTVFormats);
    if (c.pass==Pass::forward) std::copy(std::begin(formats)+3,std::end(formats),desc.RTVFormats);
    auto family=shader_fixture::Family::standard;
    assert(mhwi::classify_equipment_pipeline(desc,family)==c.pass && family==c.family);
    ComPtr<Pipeline> pipeline;
    ComPtr<Root> compatible;
    auto hr=create_pipeline(device.Get(),&desc,IID_PPV_ARGS(&pipeline));
    if ((root_case==RootCase::pixel_only || root_case==RootCase::wrong_space) && hr==E_INVALIDARG) {
        assert(!pipeline);
        // The VS needs b3 in space 0. Use a compatible table PSO to exercise the rejected live root at draw.
        compatible=shader_root(RootCase::table,slot);
        desc.pRootSignature=compatible.Get();
        hr=create_pipeline(device.Get(),&desc,IID_PPV_ARGS(&pipeline));
        std::cout<<"incompatible root "<<int(root_case)<<" rejected at PSO creation; exercising list root for pass "<<int(c.pass)<<'\n';
    }
    if (FAILED(hr)) std::cerr<<"CreateGraphicsPipelineState hr=0x"<<std::hex<<hr<<std::dec
        <<" pass="<<int(c.pass)<<" input="<<int(input)<<" root="<<int(root_case)<<std::endl;
    assert(SUCCEEDED(hr));
    const auto tag=metadata<DrawPipeline>(pipeline.Get(),pipeline_tag);
    if (c.pass==Pass::none) {
        assert(tag && tag->pass==Pass::none && !tag->record_layout);
    } else if (input==InputCase::captured || input==InputCase::append) {
        const UINT expected=early ? early_slot : metadata<UINT>(desc.pRootSignature,model_root_tag).value_or(UINT_MAX);
        assert(tag && tag->pass==c.pass && tag->family==c.family && tag->record_layout && tag->model_parameter==expected);
        assert(tag->require_verified_root==strict);
    } else assert(!tag);
    return {root,pipeline,slot};
}

TaggedPass shader_pso(const fs::path& dir, const shader_fixture::Pair& pair, const shader_fixture::Case& c,
                      InputCase input, RootCase root_case, ComPtr<Root> root={}, UINT early_slot=UINT_MAX) {
    const bool strict=pair.require_verified_root && (&c==&pair.passes[0] || &c==&pair.passes[1]);
    return shader_pso(dir,c,pair.offsets,strict,input,root_case,root,early_slot);
}

enum class PairCase { normal, no_color, reversed, b3, dsv, ib, predicate, foreign_owner,
                      duplicate, new_frame, revision, queue, switch_depth, switch_color, stale_depth_address };
void shader_draws(const fs::path& shaders, const fs::path& assets, const fs::path& shape,
                  std::string_view id, std::optional<unsigned> neighbor_ordinal,
                  const fs::path& early_layout={}, bool recover=false) {
    auto target=load_target(assets,shape);
    assert(target.key_count==1);
    auto& model=*target.model;
    model.vb.upload(model.raw.data()+model.vb_offset,target.g.vb_bytes);
    model.ib.upload(model.raw.data()+model.ib_offset,target.g.ib_bytes);
    const auto address=model_constants_base+256*target.id.first;
    std::memcpy(owners.data()+6*256,owners.data()+256*target.id.first,256);
    const auto& pairs=shader_fixture::pairs;
    auto pair=std::find_if(std::begin(pairs),std::end(pairs),[&](const auto& p){return id==p.id;});
    if (pair==std::end(pairs)) throw std::runtime_error("unknown shader pair");
    const auto& depth=pair->passes[0];
    const auto& color=pair->passes[1];
    std::vector<unsigned char> half;
    if (id!="S01") {
        auto ref=shape;
        std::ifstream file(ref.replace_extension(".half-vb"), std::ios::binary);
        half.assign(std::istreambuf_iterator<char>(file), {});
        assert(half.size()==size_t(target.g.vertices)*target.g.stride);
    }
    Stream alternate_ib;
    alternate_ib.upload(model.raw.data()+model.ib_offset,target.g.ib_bytes);
    ComPtr<Root> early;
    if (!early_layout.empty()) {
        assert(pair->require_verified_root);
        std::ifstream file(early_layout,std::ios::binary);
        std::vector<unsigned char> blob{std::istreambuf_iterator<char>(file),{}};
        assert(blob.size()==484 && sha256(blob.data(),blob.size())=="ff94685841e5dc345b021b9e268a0522ad7ce37264e0ebe7c05e068825652741");
        assert(SUCCEEDED(device->CreateRootSignature(0,blob.data(),blob.size(),IID_PPV_ARGS(&early))));
        assert(!metadata<UINT>(early.Get(),model_root_tag));
        assert(!model_parameter(early.Get(),true));
        if (recover) {
            startup_depth_identity=startup_depth_root_identity(device.Get());
            ComPtr<IUnknown> actual;
            assert(SUCCEEDED(early.As(&actual)) && actual.Get()==startup_depth_identity.Get());
            // Bind before PSO creation as well; neither observer may depend on the other running first.
            Commands first;
            set_root(first.list.Get(),early.Get());
            assert(lists.at(first.list.Get()).model_parameter==12u);
            std::cout<<"PASS early root: canonical IUnknown match; list slot 12 before PSO creation\n";
        }
    }
    const UINT early_slot=recover ? 12u : UINT_MAX;
    const auto good_depth=shader_pso(shaders,*pair,depth,InputCase::captured,RootCase::direct,early,early_slot);
    const auto good_color=shader_pso(shaders,*pair,color,InputCase::captured,RootCase::direct);
    if (early)
        std::cout<<"cold depth PSO slot="<<metadata<DrawPipeline>(good_depth.pipeline.Get(),pipeline_tag)->model_parameter
                 <<" color slot="<<metadata<DrawPipeline>(good_color.pipeline.Get(),pipeline_tag)->model_parameter<<'\n';

    auto run=[&](const TaggedPass& dp,const TaggedPass& cp,PairCase which,float expected,bool inspect=false,
                 const char* phase=nullptr) {
        Commands commands;
        std::vector<Result> results;
        auto issue=[&](Pass pass, SIZE_T dsv) {
            const bool color_pass=pass==Pass::color;
            const auto& tagged=color_pass ? cp : dp;
            results.push_back(record(commands,target,pass,{expected},false,inspect,true,[&](List* list) {
                if ((which==PairCase::switch_depth && !color_pass) || (which==PairCase::switch_color && color_pass)) {
                    const auto& previous=color_pass ? good_color : good_depth;
                    set_root(list,previous.root.Get());
                    set_cbv(list,previous.binding,address);
                }
                const bool stale=which==PairCase::stale_depth_address && !color_pass;
                if (stale) {
                    set_root(list,good_depth.root.Get());
                    set_cbv(list,good_depth.binding,address);
                    set_root(list,good_color.root.Get());
                }
                set_root(list,tagged.root.Get());
                set_pipeline(list,tagged.pipeline.Get());
                if (early && !color_pass && tagged.root.Get()==early.Get())
                    assert(lists.at(list).model_parameter.value_or(UINT_MAX)==early_slot);
                auto cbv=address;
                if (which==PairCase::foreign_owner) cbv=model_constants_base+7*256;
                if (which==PairCase::b3 && color_pass) cbv=model_constants_base+6*256;
                if (!stale) set_cbv(list,tagged.binding,cbv);
                auto& state=lists.at(list);
                state.dsv=dsv;
                if (which==PairCase::ib && color_pass) {
                    auto ib=state.index;
                    ib.BufferLocation=alternate_ib.proof->address;
                    set_index(list,&ib);
                }
                if (which==PairCase::predicate)
                    set_predicate(list,predicate_values.Get(),0,D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
                // A position passthrough shader measures the selected VB with stream output.
                // Keep the observer's real PSO/root and replace only the WARP measurement shader.
                list->SetGraphicsRootSignature(signature.Get());
                list->SetPipelineState(pso.Get());
            }));
        };
        if (which==PairCase::reversed) issue(Pass::color,1);
        issue(Pass::depth,1);
        if (which!=PairCase::reversed && which!=PairCase::no_color) issue(Pass::color,which==PairCase::dsv ? 2 : 1);
        if (which==PairCase::duplicate) {
            issue(Pass::depth,2);
            issue(Pass::color,2);
        }
        auto& state=lists.at(commands.list.Get());
        if (early && !recover && !phase) {
            assert(state.candidates.size()==2 && !state.candidates[0].weight && state.candidates[1].weight);
        }
        if (which==PairCase::switch_depth || which==PairCase::switch_color || which==PairCase::stale_depth_address) {
            assert(state.candidates.size()==2);
            const auto& rejected=state.candidates[which==PairCase::switch_color ? 1 : 0];
            if (which==PairCase::stale_depth_address) {
                // The rebound root has valid layout metadata. A missing CBV prevents a submit pair.
                assert(std::get<2>(rejected.key)==0);
            } else {
                assert(std::get<2>(rejected.key)==address && !rejected.weight);
            }
        }
        if (which==PairCase::b3 || which==PairCase::ib || which==PairCase::dsv)
            assert(state.candidates.size()==2 && state.candidates[0].key!=state.candidates[1].key);
        if (which==PairCase::new_frame || which==PairCase::revision || which==PairCase::queue)
            assert(state.candidates.size()==2 && state.candidates.front().weight && state.candidates.back().weight);
        if (which==PairCase::new_frame) ++frame;
        auto& preview=fixture_resource(target.id);
        if (which==PairCase::revision) ++preview.revision;
        if (which==PairCase::queue) {
            D3D12_COMMAND_QUEUE_DESC desc{};
            desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
            ComPtr<Queue> other;
            assert(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&other))));
            queue=other;
        }
        commands.execute();
        if (which==PairCase::revision) --preview.revision;
        if (which==PairCase::new_frame) --frame;
        const auto* exact=expected==0.f ? model.raw.data()+model.vb_offset+target.g.vertex_data_offset_bytes : half.data();
        for (size_t i=0; i<results.size(); ++i) {
            const auto& r=results[i];
            if (phase) {
                assert(which==PairCase::normal && results.size()==2 && inspect);
                std::cout << "GPU " << id << ' ' << phase << ' ' << (i==0 ? "depth" : "color");
            }
            r.check(expected!=0.f && half.empty() ? nullptr : exact,phase!=nullptr);
            if (inspect) assert(r.copied_view);
        }
    };
    next_frame();
    run(good_depth,good_color,PairCase::normal,0,true,"initial");
    if (early && !recover) {
        write({target},{{.5f}});
        next_frame();
        run(good_depth,good_color,PairCase::normal,0);
        std::cout<<"PASS cold depth without proof: PSO and list unknown, both indexed streams native at 0.5\n";
        return;
    }
    write({target},{{.5f}});
    next_frame();
    run(good_depth,good_color,PairCase::normal,.5f,true,"half");
    for (auto input : {InputCase::append,InputCase::semantic,InputCase::index,InputCase::slot,
                       InputCase::format,InputCase::instance,InputCase::offset}) {
        const bool valid=input==InputCase::append;
        // Each bad side is paired with a valid partner. Both must render native positions.
        run(shader_pso(shaders,*pair,depth,input,RootCase::direct),good_color,PairCase::normal,valid ? .5f : 0.f,valid);
        run(good_depth,shader_pso(shaders,*pair,color,input,RootCase::direct),PairCase::normal,valid ? .5f : 0.f,valid);
    }
    for (auto kind : {RootCase::wrong_slot,RootCase::table,RootCase::pixel_only,RootCase::wrong_space,RootCase::unobserved}) {
        if (!pair->require_verified_root && (kind==RootCase::wrong_space || kind==RootCase::unobserved)) continue;
        const auto bad_depth=shader_pso(shaders,*pair,depth,InputCase::captured,kind);
        const auto bad_color=shader_pso(shaders,*pair,color,InputCase::captured,kind);
        if (pair->require_verified_root) {
            // Exercise both proofs independently, always writing a fresh, valid owner address.
            run(bad_depth,good_color,PairCase::switch_depth,0);
            run(good_depth,bad_color,PairCase::switch_color,0);
            run({bad_depth.root,good_depth.pipeline,12},good_color,PairCase::switch_depth,0);
            run(good_depth,{bad_color.root,good_color.pipeline,21},PairCase::switch_color,0);
            run({good_depth.root,bad_depth.pipeline,12},good_color,PairCase::switch_depth,0);
            run(good_depth,{good_color.root,bad_color.pipeline,21},PairCase::switch_color,0);
            std::cout<<"PASS paired native SO: invalid root="<<int(kind)<<" on either side; PSO, live switch and PSO-only rejection\n";
        } else {
            run(bad_depth,good_color,PairCase::normal,0);
            run(good_depth,bad_color,PairCase::normal,0);
        }
    }
    if (pair->require_verified_root) {
        run(good_depth,good_color,PairCase::stale_depth_address,0);
        std::cout<<"PASS returning to a verified depth root requires a fresh CBV write\n";
        const shader_fixture::Case legacy_depths[] = {
            {"cc5407e7d9988b37c93a8ffda6bcd53bad1b0f6ca225d9a819f49f4e47a4f9af",Pass::depth,shader_fixture::Family::leg,true,0},
            {"d3ddc099f279edd62828c05b10b3c4abfd3423be48d5a6ca41158240dd12e298",Pass::depth,shader_fixture::Family::equipment_depth_slot5,true,0},
            {"5888515e857d8da168df6bdf93a2fb4a1809a642dceb2949a62dfbc07758330d",Pass::depth,shader_fixture::Family::equipment_depth_slot5,true,0},
            {"f0687772cc8d8c7061bdb4f882af13125caae4bd06996a21cb7bd31a48751e16",Pass::depth,shader_fixture::Family::equipment_depth_slot5,true,0}
        };
        for (const auto& legacy : legacy_depths) {
            auto dp=shader_pso(shaders,*pair,legacy,InputCase::captured,RootCase::unobserved);
            run(dp,good_color,PairCase::normal,.5f,true);
            std::cout<<"PASS legacy unobserved root, slot "<<dp.binding<<" VS "<<legacy.hash<<" both SO deformed\n";
            if (recover && legacy.family==shader_fixture::Family::leg) {
                auto same_root=shader_pso(shaders,*pair,legacy,InputCase::captured,RootCase::direct,early);
                run(same_root,good_color,PairCase::normal,.5f,true);
                std::cout<<"PASS legacy slot 12 on the recovered object with its original PSO metadata policy\n";
            }
        }
    }
    std::cout<<"PASS both real PSO tags, APPEND, six wrong input layouts and three wrong roots per side\n";
    for (auto which : {PairCase::no_color,PairCase::reversed,PairCase::b3,PairCase::dsv,PairCase::ib,
                       PairCase::predicate,PairCase::foreign_owner,PairCase::duplicate,PairCase::new_frame,PairCase::revision})
        run(good_depth,good_color,which,0);
    {
        Commands commands;
        const unsigned ordinal=neighbor_ordinal.value_or(target.id.second==0 ? 1u : 0u);
        assert(ordinal!=target.id.second);
        Target neighbor{{target.id.first,ordinal},geometry_at(model.raw,ordinal),&model,{},0};
        std::vector<Result> native;
        for (auto pass : {Pass::depth,Pass::color}) {
            const auto& tagged=pass==Pass::depth ? good_depth : good_color;
            native.push_back(record(commands,neighbor,pass,{},false,true,true,[&](List* list) {
                set_root(list,tagged.root.Get());
                set_pipeline(list,tagged.pipeline.Get());
                set_cbv(list,tagged.binding,address);
                list->SetGraphicsRootSignature(signature.Get());
                list->SetPipelineState(pso.Get());
            }));
        }
        assert(lists.at(commands.list.Get()).candidates.empty());
        commands.execute();
        for (const auto& r:native) r.check();
        std::cout<<"PASS unselected neighbor LOD0/"<<ordinal<<" record "<<neighbor.g.record<<" both passes native\n";
    }
    run(good_depth,good_color,PairCase::normal,.5f,true);
    write({target},{{0.f}});
    next_frame();
    run(good_depth,good_color,PairCase::normal,0,true,"restored");
    write({target},{{.5f}});
    next_frame();
    run(good_depth,good_color,PairCase::normal,.5f,true);
    run(good_depth,good_color,PairCase::queue,0);
    std::cout<<"PASS native SO for missing/reversed pair, mismatched b3/DSV/IB, predicate, foreign owner, "
               "duplicate target, stale frame/revision and different submit queue; zero/half/zero controls\n";
}
} // namespace fixture
