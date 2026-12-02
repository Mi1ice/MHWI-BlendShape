    std::array<Service,Catalog::capacity> directory{};
    std::array<Batch,16> work{};
    Id lastProduction{}, lastPublication{}, lastPrepare{}, submitSerial{};
    const Pairing pairing;
    std::ostream* journal;
    template<class... T> void event(const char* name,T... values) noexcept {
        if(!journal)return;
        try {
            *journal<<name;
            ((*journal<<' '<<values),...);
            *journal<<'\n';
            if(!*journal)stop("audit_incomplete");
        } catch(...) {stop("audit_incomplete");}
    }
