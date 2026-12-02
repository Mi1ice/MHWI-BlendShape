// A production ticket carries only immutable logical identity.
struct Pairing {
    Id manager,wear,load,preview,unit,record;
    Revision asset;
    bool owns(Publisher p) const {
        return p.manager==manager && p.wear==wear && p.load==load && p.revision==preview &&
               p.unit==unit && p.record==record;
    }
};
struct Demand {
    Publisher source{};
    Id publication{};
    Ticket content{};
    bool operator==(const Demand&) const = default;
};
struct Service {
    Demand demand{};
    Weights weights;
    unsigned working{};
    bool exposed{}, stockOnly{};
};
struct Birth {
    Id id{};
    unsigned worker{};
    bool operator==(const Birth&) const = default;
};
struct Handoff {
    Birth birth{};
    List* list{};
    Id generation{};
    bool handed{};
};
struct WorkId {
    Demand demand{};
    Id prepare{};
    bool operator==(const WorkId&) const = default;
};
struct Batch {
    WorkId token{};
    Group pin{};
    unsigned workers{}, returned{};
    std::array<Handoff,8> receipts{};
};
