// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "WindowForms.h"
#include <algorithm>
#include <bitset>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <tuple>
#include <vector>

namespace WindowTables {
namespace fs=std::filesystem;

inline bool nextLine(std::istream& in,std::string& line) {
    while(std::getline(in,line)) {
        if(line.starts_with("\xEF\xBB\xBF")) line.erase(0,3);
        if(!line.empty() && line.back()=='\r') line.pop_back();
        if(!line.empty() && line.front()!='#') return true;
    }
    return false;
}
inline bool hex(std::string_view text,unsigned& value) {
    const auto end=text.data()+text.size();
    const auto result=std::from_chars(text.data(),end,value,16);
    return result.ec==std::errc{} && result.ptr==end;
}

inline std::string pluginName(std::string_view text) {
    if(text.size()<5 || text.size()>1024 || text.front()==' ' ||
       text.find_first_of("\\/:*?\"<>|")!=text.npos ||
       std::ranges::any_of(text,[](unsigned char c){return c<32;})) return {};
    const std::string ext(text.substr(text.size()-4));
    if(_stricmp(ext.c_str(),".esp") && _stricmp(ext.c_str(),".esm") && _stricmp(ext.c_str(),".esl")) return {};
    // Refuse lossy conversion rather than loading a similarly named file.
    const int length=static_cast<int>(text.size());
    const auto count=::MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),length,nullptr,0);
    if(!count) return {};
    std::wstring wide(count,L'\0');
    if(!::MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),length,wide.data(),count)) return {};
    auto name=Paths::Narrow(wide);
    return Paths::Widen(name)==wide ? name : std::string{};
}

struct Layer {
    fs::path folder;
    WindowForms::Index files=WindowForms::files();
    size_t priority{};

    bool compatible() const {
        const auto file=folder/L"Version.tsv";
        std::error_code error;
        if(!fs::exists(file,error)) return !error;
        std::ifstream in(file);
        std::string line;
        return nextLine(in,line) && line=="format\tversion" &&
               nextLine(in,line) && line=="WindowsNG\t1" && !nextLine(in,line) && in.eof();
    }
    bool readPlugins() {
        const auto file=folder/L"Plugins.tsv";
        std::error_code error;
        if(!fs::exists(file,error)) return !error;
        std::ifstream in(file);
        std::string line;
        if(!nextLine(in,line) || line!="prefix\tplugin") return false;
        std::bitset<0xFE> assigned;
        while(nextLine(in,line)) {
            const std::string_view s(line);
            unsigned prefix{};
            if(s.find('\t')!=2 || !hex(s.substr(0,2),prefix) || prefix<5 ||
               prefix>=assigned.size() || assigned.test(prefix)) return false;
            assigned.set(prefix);
            const auto name=pluginName(s.substr(3));
            if(name.empty()) return false;
            if(!files.bind(prefix,name))
                logger::warn("Living Windows: {} plugin {} unavailable, skipping dependent rows",Paths::Utf8(folder),line.substr(3));
        }
        return in.eof();
    }
};
using PaneKey=std::tuple<RE::FormID,RE::FormID,int,int,int>;
inline PaneKey paneKey(RE::FormID cell,RE::FormID ref,RE::NiPoint3 p) {
    return {cell,ref,std::lround(p.x*100.f),std::lround(p.y*100.f),std::lround(p.z*100.f)};
}

// Each table is loaded in its own pass. The last removal of a pane sets
// the earliest layer that can contribute to it across all five tables.
struct Layers {
    std::vector<Layer> order;
    std::map<PaneKey,size_t> removals;
    // Resolve each folder's prefixes before combining profiles. These aliases
    // affect only the measured glass outline, never the placed wall's identity.
    std::map<RE::FormID,RE::FormID> arches;

    auto begin() const { return order.begin(); }
    auto end() const { return order.end(); }
    RE::FormID archBase(RE::FormID base) const {
        const auto it=arches.find(base);
        return it==arches.end() ? base : it->second;
    }
    bool includes(const Layer& layer,const PaneKey& key) const {
        const auto it=removals.find(key);
        return it==removals.end() || layer.priority>=it->second;
    }
    void readRemovals(const Layer& layer);
    void readArches(const Layer& layer);
};
inline Layers load(const fs::path& root) {
    Layers layers;
    auto add=[&](const fs::path& dir) {
        Layer layer{dir};
        if(!layer.compatible()) {
            logger::warn("Living Windows: unsupported or invalid Version.tsv in {}, skipped",Paths::Utf8(dir));
            return;
        }
        if(!layer.readPlugins()) {
            logger::warn("Living Windows: invalid Plugins.tsv in {}, ignoring custom mappings",Paths::Utf8(dir));
            if(dir!=root) return;
            layer.files=WindowForms::files();
        }
        layer.priority=layers.order.size();
        if(dir!=root) layers.readRemovals(layer);
        layers.readArches(layer);
        layers.order.push_back(std::move(layer));
    };
    add(root);
    const auto patches=root/L"Patches";
    std::error_code error;
    std::vector<fs::path> folders;
    if(fs::exists(patches,error)) {
        for(fs::directory_iterator it(patches,error),end; !error && it!=end; it.increment(error)) {
            std::error_code status;
            if(it->is_directory(status)) folders.push_back(it->path());
        }
    }
    if(error) logger::warn("Living Windows: could not enumerate {}",Paths::Utf8(patches));
    std::ranges::sort(folders,{},[](const auto& p){return p.filename().wstring();});
    for(const auto& dir:folders) {
        if(dir.filename()==L"00-WindowShadowsUltimate") {
            auto* data=RE::TESDataHandler::GetSingleton();
            if(!data || !data->GetLoadedModIndex("Window Shadows Ultimate.esp")) continue;
        }
        add(dir);
    }
    return layers;
}

// Derive ID columns from the public v1 headers. All joins happen after
// resolving IDs, including keys shared by patches with different mappings.
struct Schema {
    const wchar_t* file;
    std::string_view header;
    enum Kind { value, form, blocker, shellHint, original };
    std::array<Kind,28> fields{};
    size_t count{};
    consteval Schema(const wchar_t* name,std::string_view columns):file(name),header(columns) {
        const bool shelter=columns.ends_with("\tclear\tshell");
        while(!columns.empty()) {
            const auto end=columns.find('\t');
            const auto key=columns.substr(0,end);
            auto& field=fields[count++];
            if(key.starts_with("block")) field=blocker;
            else if(key=="original") field=original;
            else if(key=="shell" && shelter) field=shellHint;
            else if(key=="cell" || key=="ref" || key=="base" || key=="door" || key=="linked" ||
                    key=="shell" || key=="world" || key=="owner") field=form;
            if(end==columns.npos) break;
            columns.remove_prefix(end+1);
        }
    }
};
inline constexpr Schema archAliases{L"ArchAliases.tsv","base\toriginal"};
inline constexpr Schema exterior{L"Exterior.tsv",
    "cell\tref\tx\ty\tz\tworld\tshell\tbase\tX\tY\tZ\tNX\tNY\tW\tH\tbias\tstyle\tstatus\tshell_x\tshell_y\tshell_z\tshell_rx\tshell_ry\tshell_rz\tshell_scale\tu0\tu1\treason"};
inline constexpr Schema guards{L"Guards.tsv",
    "cell\tref\tx\ty\tz\towner\tblock1\tblock2\tblock3\tblock4\tblock5\tblock6"};
inline constexpr Schema removal{L"Remove.tsv","cell\tref\tx\ty\tz"};
inline constexpr Schema shelter{L"Shelter.tsv",
    "cell\tref\tx\ty\tz\train\tsnow\tcover\treach\theight\tclear\tshell"};
inline constexpr Schema sun{L"Sun.tsv",
    "cell\tref\tx\ty\tz\tvisibility"};
inline constexpr Schema windows{L"Windows.tsv",
    "cell\tdoor\tlinked\tref\tbase\tx\ty\tz\tnx\tny\tw\th\tX\tY\tZ\tNX\tNY\tscale\tstatus\tmaterial\tref_x\tref_y\tref_z\tref_rx\tref_ry\tref_rz\tref_scale\teditor"};

struct Rows {
    const Layer& layer;
    const Schema& schema;
    std::ifstream in;
    std::string line;
    std::istringstream row;
    unsigned skipped{};

    Rows(const Layer& source,const Schema& table):
        layer(source),schema(table),in(source.folder/table.file) {
        if(in && (!nextLine(in,line) || line!=schema.header)) {
            logger::warn("Living Windows: invalid header in {}",Paths::Utf8(layer.folder/schema.file));
            in.close();
        }
    }
    ~Rows() {
        if(skipped) logger::warn("Living Windows: {} incomplete or unresolved rows in {}",skipped,Paths::Utf8(layer.folder/schema.file));
    }

    bool resolveColumns() {
        const std::string_view fields(line);
        size_t start=0;
        size_t index=0;
        for(;;) {
            const auto end=fields.find('\t',start);
            const auto field=fields.substr(start,end-start);
            if(field.empty()) return false;
            const auto kind=schema.fields[index++];
            if(kind!=Schema::value) {
                const bool empty=(kind==Schema::blocker && (field=="0" || field=="00000000")) ||
                                 (kind==Schema::shellHint && field=="-");
                if(!empty) {
                    unsigned raw{};
                    if(field.size()!=8 || !hex(field,raw)) return false;
                    if(kind==Schema::original && (raw>>24)>=5) return false;
                    auto id=layer.files.resolve(raw);
                    if(!id) return false;
                    for(unsigned j=8;j;--j,id>>=4) line[start+j-1]="0123456789ABCDEF"[id&15u];
                }
            }
            if(end==fields.npos) return index==schema.count;
            if(index==schema.count) return false;
            start=end+1;
        }
    }
    bool next() {
        while(nextLine(in,line)) {
            if(!resolveColumns()) { ++skipped; continue; }
            row.clear();
            row.str(line);
            return true;
        }
        return false;
    }
};

inline void Layers::readArches(const Layer& layer) {
    Rows rows(layer,archAliases);
    unsigned count{};
    while(rows.next()) {
        RE::FormID base{},original{};
        if(!(rows.row>>std::hex>>base>>original)) { ++rows.skipped; continue; }
        // Refuse a master as the source, even if a custom prefix names a
        // master a second time. One hop to a built-in model prevents cycles.
        bool master=false;
        for(unsigned i=0;i<5;++i) master|=WindowForms::files().owns(i,base);
        if(master) { ++rows.skipped; continue; }
        arches[base]=original;
        ++count;
    }
    if(count) logger::info("Living Windows: {} arch aliases in {}",count,Paths::Utf8(layer.folder));
}

inline void Layers::readRemovals(const Layer& layer) {
    Rows rows(layer,removal);
    unsigned count{};
    while(rows.next()) {
        RE::FormID cell{},ref{};
        RE::NiPoint3 center{};
        auto& row=rows.row;
        if(!(row>>std::hex>>cell>>ref>>std::dec>>center.x) || row.get()!='\t' ||
           !(row>>center.y) || row.get()!='\t' || !(row>>center.z) || !row.eof() ||
           !(center.Length()<600000.f)) {
            ++rows.skipped;
            continue;
        }
        removals[paneKey(cell,ref,center)]=layer.priority;
        ++count;
    }
    if(count) logger::info("Living Windows: {} pane removal rows in {}",count,Paths::Utf8(layer.folder));
}
}
