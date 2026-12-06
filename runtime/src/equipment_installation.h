#pragma once
#include "equipment_shape_file.h"
#include "utf8_prefix.h"
#include <list>
#include "../include/equipment_api.h"

namespace mhwi::equipment {

struct EquipmentFileError {
    author::Charge storage;
    EquipmentFileError(std::string name, uint32_t code, std::vector<TargetId> ids = {}, std::string detail = {})
        : path(std::move(name)), status(code), targets(std::move(ids)), reason(std::move(detail)) {
        // Include the node, fixed diagnostic text and space for an attributed sibling filename.
        size_t bytes = 2048 + 2*(path.capacity()+1) + reason.capacity();
        for (const auto& id : targets) bytes += sizeof(TargetId) + id.first.capacity()+1;
        storage.add(bytes, "error records");
        storage.publish();
        mhwi::sanitize_utf8(reason.data(),reason.size());
        reason.reserve(256);
    }
    std::string path;
    uint32_t status{};
    std::vector<TargetId> targets{};
    std::string reason{};
    const char* stage{};
    uint64_t requested{}, available{};
};

using FileErrors = std::list<EquipmentFileError>;

inline unsigned missing_mesh_status(const FileErrors& errors, const TargetId& id) {
    const TargetId directory{id.first.substr(0, id.first.rfind('/') + 1), id.second};
    unsigned status = MHWI_DATA_UNCONFIGURED;
    for (const auto& error : errors) {
        for (const auto& target : error.targets) {
            const bool entire_directory = target.second == UINT_MAX && target.first == directory.first;
            if (target != id && target != directory && !entire_directory &&
                !(target.first == id.first && target.second == UINT_MAX)) continue;
            if (error.status == MHWI_DATA_INVALID) return error.status;
            status = (std::max)(status, error.status);
        }
    }
    return status;
}

inline size_t registration_bytes(const std::filesystem::path& file, const std::string& model) {
    // Map node, Preview, duplicated Geometry, list node allowance, UTF-16 path and UTF-8 label.
    return 1536 + author::multiply(file.native().size()+1, 8) + 2*(model.size()+1);
}

struct InstalledShape {
    author::Charge registration, charge;
    std::filesystem::path file;
    Submesh data;
};

// Resolve every claim in the directory before publishing any of its draw targets.
struct PathOrder {
    bool operator()(const std::filesystem::path& a, const std::filesystem::path& b) const noexcept {
        const int order = CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE);
        return order == CSTR_EQUAL ? a.native() < b.native() : order == CSTR_LESS_THAN;
    }
};

struct EquipmentInstallation {
    std::map<TargetId, InstalledShape> shapes;
    FileErrors errors;

    template<class Publish, class Undo>
    void read_directory(const ModelSource& source, const std::filesystem::path& directory, Publish& publish, Undo& undo) {
        namespace fs = std::filesystem;
        std::error_code ec;
        author::Charge listing;
        struct Claim {
            Claim() = default;
            Claim(Claim&&) = default;
            Claim(const Claim&) = delete;
            FileErrors receipt;
            uint64_t fingerprint{};
            bool valid{};
        };
        struct Container {
            std::string model;
            ShapeDirectory index;
            FileErrors receipt;
            std::vector<Claim> claims;
        };
        std::map<fs::path, Container, PathOrder> files;
        const auto directory_name = resource_directory(directory, source.native);
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
            const auto& path = it->path();
            if (_wcsicmp(path.extension().c_str(), L".mhwishape")) continue;
            listing.add(1024 + author::multiply(path.native().size()+1, 24), "directory paths");
            auto& item = files[path];
            item.model = directory_name + "/" + normalized_resource_path(path.stem().u8string()) + ".mod3";
            item.receipt.emplace_back(path.u8string(), MHWI_DATA_UNREADABLE,
                                      std::vector<TargetId>{{item.model,UINT_MAX}});
        }
        if (ec && ec != std::errc::no_such_file_or_directory) {
            errors.emplace_back(directory.u8string(), MHWI_DATA_UNREADABLE,
                                std::vector<TargetId>{{directory_name+"/",UINT_MAX}}, ec.message());
            return;
        }

        auto attempt = [&](FileErrors& receipt, auto action) {
            auto& err = receipt.front();
            try {
                action();
                return true;
            } catch (const author::Limit& e) {
                err.status = MHWI_DATA_INVALID;
                err.stage = e.stage;
                err.requested = e.request;
                err.available = e.available;
            } catch (const std::bad_alloc&) {
                err.stage = "allocation unavailable";
            } catch (const std::runtime_error& e) {
                std::string_view reason = e.what();
                bool unreadable = reason.rfind("cannot ",0)==0 || reason.rfind("invalid MOD3",0)==0 || dynamic_cast<const fs::filesystem_error*>(&e);
                bool mismatch = reason.rfind("base_mismatch:",0)==0;
                err.status = unreadable ? MHWI_DATA_UNREADABLE : mismatch ? MHWI_DATA_BASE_MISMATCH : MHWI_DATA_INVALID;
                err.stage = unreadable ? "file read" : mismatch ? "pairing" : "format";
                err.reason.assign(reason.data(), mhwi::utf8_prefix(reason,255));
                mhwi::sanitize_utf8(err.reason.data(),err.reason.size());
                if (reason.rfind("legacy V3",0)==0) err.targets.clear();
            }
            try { author::checkpoint("error registration"); }
            catch (const std::bad_alloc&) { err.status=MHWI_DATA_UNREADABLE; err.stage="error registration allocation"; }
            errors.splice(errors.end(), receipt);
            return false;
        };
        size_t candidates{};
        for (auto& [file, item] : files) {
            attempt(item.receipt, [&] {
                auto input = open_shape(file);
                item.index = read_directory_index(input);
                slot_for(item.model);
                const auto count = item.index.blocks.size();
                listing.add(author::multiply(count,sizeof(Claim)+sizeof(TargetId*)+64), "V4 block claims");
                item.claims.resize(count);
                for (size_t i=0; i<count; ++i) {
                    auto& claim = item.claims[i];
                    const auto& block = item.index.blocks[i];
                    claim.receipt.emplace_back(file.u8string(), MHWI_DATA_UNREADABLE,
                        std::vector<TargetId>{{item.model,block.ordinal}});
                    claim.valid = attempt(claim.receipt, [&] {
                        author::Charge probe;
                        read_block(input, block, source, item.model, &probe, &claim.fingerprint);
                        author::checkpoint("claim");
                    });
                    if (claim.valid) ++candidates;
                }
            });
        }
        struct Batch {
            Undo& undo;
            std::vector<const TargetId*> ids;
            ~Batch() { for (auto it=ids.rbegin(); it!=ids.rend(); ++it) undo(**it); }
        } batch{undo, {}};
        // Receipt target IDs remain alive until after rollback or final success.
        batch.ids.reserve(candidates);
        for (auto& [file, item] : files) {
            if (item.receipt.empty()) continue;
            auto input = std::ifstream{};
            if (!attempt(item.receipt, [&] {
                author::checkpoint("reopen");
                input = open_shape(file);
                const auto current = read_directory_index(input);
                if (current.fingerprint != item.index.fingerprint)
                    throw std::runtime_error("directory changed during validation");
            })) return;
            for (size_t i=0; i<item.claims.size(); ++i) {
                auto& claim = item.claims[i];
                if (!claim.valid) continue;
                auto& expected = claim.receipt.front().targets.front();
                bool prepared = false;
                const bool published = attempt(claim.receipt, [&] {
                    uint64_t fingerprint{};
                    author::Charge charge;
                    auto target = read_block(input,item.index.blocks[i],source,item.model,&charge,&fingerprint);
                    if (fingerprint != claim.fingerprint) throw std::runtime_error("directory changed during validation");
                    prepared = true;
                    author::Charge registration;
                    registration.add(registration_bytes(file, expected.first), "registration metadata");
                    registration.publish();
                    charge.publish();
                    publish(file,target,expected,charge,registration);
                    batch.ids.push_back(&expected);
                });
                if (!published && !prepared) return;
            }
        }
        batch.ids.clear();
    }

    void collect(const std::filesystem::path& file, Submesh& target, const TargetId& id,
                 author::Charge& charge, author::Charge& registration) {
        InstalledShape item;
        item.file = file;
        item.data = std::move(target);
        item.charge.swap(charge);
        item.registration.swap(registration);
        if (!shapes.try_emplace(id, std::move(item)).second)
            throw std::runtime_error("duplicate registration");
    }
    void read_directory(const ModelSource& source, const std::filesystem::path& directory) {
        auto publish = [&](auto&... args) { collect(args...); };
        auto undo = [&](const TargetId& id) { shapes.erase(id); };
        read_directory(source, directory, publish, undo);
    }

    template<class Publish, class Undo>
    void discover(const ModelSource& source, Publish publish, Undo undo) {
        namespace fs = std::filesystem;
        author::Charge directory_bytes;
        std::map<fs::path, FileErrors, PathOrder> directories;
        for (const auto* sex : {L"f_equip", L"m_equip"}) {
            const auto root = source.native / L"pl" / sex;
            std::error_code ec;
            for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code entry_error;
                if (!it->is_directory(entry_error)) {
                    if (entry_error) errors.push_back({it->path().u8string(), MHWI_DATA_UNREADABLE});
                    continue;
                }
                for (const auto* part : {L"arm", L"body", L"helm", L"leg", L"wst"}) {
                    const auto dir = it->path() / part / L"mod";
                    if (directory_slot(resource_directory(dir, source.native)).empty()) continue;
                    std::error_code exists_error;
                    if (!fs::exists(dir, exists_error) && !exists_error) continue;
                    directory_bytes.add(192 + author::multiply(dir.native().size()+1, 4), "equipment directories");
                    directories[dir].emplace_back(dir.u8string(), MHWI_DATA_UNREADABLE,
                        std::vector<TargetId>{{resource_directory(dir, source.native)+"/",UINT_MAX}});
                }
            }
            if (ec && ec != std::errc::no_such_file_or_directory)
                errors.push_back({root.u8string(), MHWI_DATA_UNREADABLE, {}, ec.message()});
        }
        for (auto& [dir, emergency] : directories) {
            auto& fallback = emergency.front();
            try {
                read_directory(source, dir, publish, undo);
            } catch (const std::bad_alloc&) {
                fallback.stage = "directory allocation";
                errors.splice(errors.end(), emergency);
            } catch (const author::Limit& e) {
                fallback.status = MHWI_DATA_INVALID;
                fallback.stage = e.stage;
                fallback.requested = e.request;
                fallback.available = e.available;
                errors.splice(errors.end(), emergency);
            }
            emergency.clear();
        }
    }
    void discover(const ModelSource& source) {
        discover(source, [&](auto&... args) { collect(args...); }, [&](const TargetId& id) { shapes.erase(id); });
    }
};
}
