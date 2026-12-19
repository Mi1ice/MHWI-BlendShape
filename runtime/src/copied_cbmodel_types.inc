// Split and direct CBModel buffers are distinguished by address, not adapter vendor.
namespace copied {
using Device = ID3D12Device;
using Resource = ID3D12Resource;
using Heap = ID3D12DescriptorHeap;
using Cpu = D3D12_CPU_DESCRIPTOR_HANDLE;
using Gpu = D3D12_GPU_DESCRIPTOR_HANDLE;
using HeapType = D3D12_DESCRIPTOR_HEAP_TYPE;
using Fence = ID3D12Fence;
using Signal = Method<14, HRESULT, Queue, Fence*, UINT64>;
using Wait = Method<15, HRESULT, Queue, Fence*, UINT64>;
using SetHeaps = Method<28, void, List, UINT, Heap* const*>;
using SetTable = Method<32, void, List, UINT, Gpu>;
using MakeCbv = Method<17, void, Device, const D3D12_CONSTANT_BUFFER_VIEW_DESC*, Cpu>;
using MakeSrv = Method<18, void, Device, Resource*, const D3D12_SHADER_RESOURCE_VIEW_DESC*, Cpu>;
using MakeUav = Method<19, void, Device, Resource*, Resource*, const D3D12_UNORDERED_ACCESS_VIEW_DESC*, Cpu>;
using Copies = Method<23, void, Device, UINT, const Cpu*, const UINT*, UINT, const Cpu*, const UINT*, HeapType>;
using Simple = Method<24, void, Device, UINT, Cpu, Cpu, HeapType>;
UINT64 draw_base{}, sequence{}, descriptor_id{};
std::mutex descriptor_mutex;

bool split{};
UINT stride{};
struct TableLayout { UINT slot{}, index{}; };
constexpr GUID layout_tag{0x51bc4f65, 0x6844, 0x46ab, {0x95, 0x55, 0xab, 0x02, 0xf7, 0xb3, 0x21, 0x29}};
struct View { UINT64 handle{}, address{}, version{}; UINT size{}; };
struct Span { UINT64 cpu{}, gpu{}; UINT count{}; };
struct Recording {
    Span heap{};
    UINT64 table{};
    TableLayout layout{UINT_MAX, 0};
    bool confirmed{};
};
struct Copy { UINT64 src{}, dst{}, bytes{}; bool valid{}; };
// Submit only with the same descriptor, copy, owner, wear and geometry.
struct Evidence {
    UINT64 handle{}, version{}, copy{}, recorded_at{}, owner_epoch{}, wear{}, frame_id{}, vb{};
    UINT indices{}, stride{}, part{UINT_MAX}, mesh{};
    INT base{};
    bool confirmed{}, previous_frame{};
};
}
