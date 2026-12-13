#include "../native_handles.h"
#include "windows_text.h"
#include <algorithm>
#include <chrono>
#include <charconv>
#include <cstdio>
#include <strings.h>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace winlite::files {
namespace {
using Lines=std::list<string>;
std::mutex commitLock;
// Raw undo records use a reversible one-byte mapping, including unknown data.
Text rawText(string_view bytes) {
    Text out;
    out.reserve(bytes.size());
    for (unsigned char c:bytes) if (c!='\r') out+=char16_t(c);
    return out;
}
string rawBytes(View s,const string& eol) {
    string out;
    for (auto c:s) {
        check(c<=255 && c!='\r' && c!=0,"Expected an escaped Wine value");
        if (c=='\n') out+=eol;
        else out+=char(c);
    }
    return out;
}
Text strip(View s) {
    while (s.starts_with(u'\\')) s.remove_prefix(1);
    while (s.ends_with(u'\\') || s.ends_with(u'\0')) s.remove_suffix(1);
    return Text(s);
}
int digit(char c) {
    if (c>='0' && c<='9') return c-'0';
    if (c>='a' && c<='f') return c-'a'+10;
    if (c>='A' && c<='F') return c-'A'+10;
    return -1;
}
Text decode(string_view s) {
    Text out;
    for (size_t i=0;i<s.size();++i) {
        unsigned char c=s[i];
        if (c!='\\' || i+1==s.size()) {out+=c;continue;}
        c=s[++i];
        if (c=='x' && i+1<s.size() && digit(s[i+1])>=0) {
            unsigned v=0;
            for (int n=0;n<4 && i+1<s.size() && digit(s[i+1])>=0;++n)
                v=v*16+digit(s[++i]);
            out+=char16_t(v);
        } else out+=c=='n'?'\n':c=='r'?'\r':c=='t'?'\t':c=='0'?0:c;
    }
    return out;
}
string escape(View value, bool key = false) {
    string result;
    for (char16_t c:value) {
        if (!key && c=='\n') result+="\\n";
        else if (!key && c=='\r') result+="\\r";
        else if (!key && c=='\t') result+="\\t";
        else if (!key && !c) result+="\\0";
        else if (c<32 || c>126) {
            char escaped[8];
            snprintf(escaped,sizeof escaped,"\\x%04x",unsigned(c));
            result+=escaped;
        } else {
            if (c=='\\'||c=='"'||(key && (c=='['||c==']'))) result+='\\';
            result+=char(c);
        }
    }
    return result;
}
string keyHeader(View key) { return "["+escape(key,true)+"] "; }

string valueHead(View name) {
    return name.empty() ? "@=" : "\""+escape(name)+"\"=";
}
string hexLine(string_view data) {
    constexpr char digits[]="0123456789abcdef";
    string line="hex:";
    size_t i=0;
    for (unsigned char ch:data) {
        if (i) line+=i%24==0 ? ",\\\n  " : ",";
        line+=digits[ch>>4];
        line+=digits[ch&15];
        ++i;
    }
    return line;
}
string parseHex(View input) {
    string out;
    int first=-1;
    for (auto c:input) {
        int n=c<128 ? digit(char(c)) : -1;
        if (n<0) continue;
        if (first<0) first=n;
        else {out+=char(first*16+n);first=-1;}
    }
    return out;
}
size_t endQuote(string_view s,char delimiter) {
    for (size_t i=1;i<s.size();++i) {
        if (s[i]=='\\') ++i;
        else if (s[i]==delimiter) return i;
    }
    return string::npos;
}
std::optional<Text> nameOf(string_view line) {
    if (line.starts_with("@=")) return Text{};
    if (!line.starts_with('"')) return {};
    auto pos=endQuote(line,'"');
    if (pos==string::npos || pos+1>=line.size() || line[pos+1]!='=') return {};
    return decode(line.substr(1,pos-1));
}
string_view content(string_view line) {
    if (line.ends_with('\n')) line.remove_suffix(1);
    if (line.ends_with('\r')) line.remove_suffix(1);
    return line;
}
struct Section {
    Text key;
    string header;
    Lines body;
    std::unordered_map<Text,Lines::iterator> values;
    bool link=false;
};

class Registry {
    Fd dir;
    string filename,eol="\n",preamble;
    struct stat identity{};
    bool exists=false,dirty=false;
    std::list<Section> sections;
    // Stable list iterators preserve file order and make indexed erasure direct.
    // Equal keys retain insertion order, including duplicates in imported hives.
    std::multimap<Text,std::list<Section>::iterator> index;
    std::unordered_map<Text,Text> links;
    Text root;
    // Keep JNI references local to the current call. Only non-ASCII keys need Java case mapping.
    static Text lower(JNIEnv* e,Text s) {
        if (std::all_of(s.begin(),s.end(),[](auto c){return c<128;})) {
            for (auto& c:s) if (c>='A' && c<='Z') c+='a'-'A';
            return s;
        }
        LocalFrame frame(e);
        auto locale=e->FindClass("java/util/Locale");
        check(locale,"Locale unavailable");
        auto field=e->GetStaticFieldID(locale,"ROOT","Ljava/util/Locale;");
        check(field,"Locale.ROOT unavailable");
        auto instance=e->GetStaticObjectField(locale,field);
        check(instance,"Locale.ROOT unavailable");
        auto str=e->FindClass("java/lang/String");
        check(str,"String unavailable");
        auto method=e->GetMethodID(str,"toLowerCase","(Ljava/util/Locale;)Ljava/lang/String;");
        check(method,"Missing case operation");
        auto result=static_cast<jstring>(e->CallObjectMethod(java(e,s),method,instance));
        check(!e->ExceptionCheck() && result,"Case conversion failed");
        return text(e,result);
    }
    void readLink(JNIEnv* e,Section& s) {
        constexpr string_view marker="\"SymbolicLinkValue\"=hex(6):";
        if (!s.link || root.empty()) return;
        auto found=s.values.find(u"symboliclinkvalue");
        if (found==s.values.end()) return;
        string_view data=content(*found->second);
        if (!data.starts_with(marker)) return;
        data.remove_prefix(marker.size());
        Text target;
        int high=-1,lowByte=-1;
        for (char c:data) {
            if (c==','||c==' '||c=='\\'||c=='\r'||c=='\n'||c=='\t') continue;
            int n=digit(c);
            if (n<0) return;
            if (high<0) {high=n;continue;}
            int b=high*16+n;
            high=-1;
            if (lowByte<0) lowByte=b;
            else {target+=char16_t(lowByte|(b<<8));lowByte=-1;}
        }
        target=strip(target);
        if (high<0 && lowByte<0 && lower(e,target).starts_with(root+u"\\"))
            links[lower(e,s.key)]=target.substr(root.size()+1);
    }
    void parse(JNIEnv* e,string_view rest,bool profile) {
        auto first=rest.find('\n');
        if (first!=rest.npos && first>0 && rest[first-1]=='\r') eol="\r\n";
        auto next=[&] {
            auto pos=rest.find('\n');
            auto line=rest.substr(0,pos==rest.npos ? rest.size() : pos+1);
            rest.remove_prefix(line.size());
            return line;
        };
        Section* current=nullptr;
        constexpr string_view prefix=";; All keys relative to ";
        while (!rest.empty()) {
            auto line=next(), body=content(line);
            if (body.starts_with('[')) {
                auto end=endQuote(body,']');
                if (end!=string::npos) {
                    current=&sections.emplace_back();
                    current->key=decode(body.substr(1,end-1));
                    current->header=line;
                    index.emplace(lower(e,current->key),std::prev(sections.end()));
                    continue;
                }
            }
            if (!current) {
                if (body.starts_with(prefix)) root=lower(e,strip(decode(body.substr(prefix.size()))));
                preamble+=line;
                continue;
            }
            if (profile) {
                // A profile transfers whole sections, including unknown value formats.
                if (current->body.empty()) current->body.emplace_back();
                current->body.back().append(line);
                continue;
            }
            if (body=="#link") current->link=true;
            auto name=nameOf(body);
            auto it=current->body.emplace(current->body.end(),line);
            if (name) {
                while (content(*it).ends_with('\\') && !rest.empty()) *it+=next();
                current->values.try_emplace(lower(e,*name),it);
            }
        }
        if (!profile) for (auto& s:sections) readLink(e,s);
    }
    Text resolve(JNIEnv* e,Text key) const {
        key=strip(key);
        if (links.empty()) return key;
        for (size_t n=0;n<=links.size();++n) {
            size_t pos=key.size();
            for (;;) {
                auto match=links.find(lower(e,key.substr(0,pos)));
                if (match!=links.end()) {
                    key=match->second+key.substr(pos);
                    break;
                }
                if (!pos) return key;
                pos=key.rfind(u'\\',pos-1);
                if (pos==key.npos) return key;
            }
        }
        throw std::runtime_error("Cyclic Wine registry link");
    }
    Section* section(JNIEnv* e,Text key,bool create) {
        key=resolve(e,key);
        auto id=lower(e,key);
        auto i=index.find(id);
        if (i!=index.end()) return &*i->second;
        if (!create) return nullptr;
        using namespace std::chrono;
        auto now=duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
        char ticks[32];
        snprintf(ticks,sizeof ticks,"#time=%llx",116444736000000000ULL+now*10000ULL);
        auto& s=sections.emplace_back();
        s.key=key;
        s.header=keyHeader(key)+std::to_string(now/1000)+eol;
        s.body.emplace_back(string(ticks)+eol);
        s.body.emplace_back(eol);
        index.emplace(std::move(id),std::prev(sections.end()));
        dirty=true;
        return &s;
    }
public:
    Registry(JNIEnv* e,const string& file,bool allowMissing,bool profile=false) {
        auto slash=file.rfind('/');
        check(slash!=file.npos,"Expected absolute registry path");
        filename=file.substr(slash+1);
        dir.Reset(open(file.substr(0,slash+1).c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC));
        check(bool(dir),"Cannot open registry directory");
        Fd source(openat(dir.Get(),filename.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW));
        if (!source) {
            check(errno==ENOENT && allowMissing,"Cannot open registry file");
            preamble="WINE REGISTRY Version 2\n\n";
            return;
        }
        check(!fstat(source.Get(),&identity) && S_ISREG(identity.st_mode),"Invalid registry file");
        exists=true;
        check(identity.st_size>=0,"Invalid registry length");
        string data(identity.st_size,0);
        exact(source.Get(),data.data(),data.size());
        verify(source.Get(),identity);
        parse(e,data,profile);
    }
    // Import and export use the same raw section storage and atomic commit as edits.
    static int syncProfile(JNIEnv* e,const string& from,const string& to,bool exporting,int64_t started) {
        Registry source(e,from,false,true);
        Registry target(e,to,exporting,true);
        if (exporting && target.preamble.empty()) target.preamble="WINE REGISTRY Version 2\n\n";
        int count=0;
        for (auto& section:source.sections) {
            auto key=lower(e,section.key);
            View path=key;
            if (!path.starts_with(u"software\\")) continue;
            path.remove_prefix(9);
            if (path.starts_with(u"wow6432node\\")) path.remove_prefix(12);
            auto first=path.substr(0,path.find(u'\\'));
            if (first.empty() || first==u"wine" || first==u"microsoft" || first==u"classes" ||
                first==u"policies" || first==u"valve" || first==u"khronos" || first==u"winlator") continue;
            // Last duplicate wins, keeping the destination's original position.
            if (&*std::prev(source.index.upper_bound(key))->second!=&section) continue;
            if (exporting) {
                string_view stamp=content(section.header);
                stamp.remove_prefix(endQuote(stamp,']')+1);
                while (stamp.starts_with(' ') || stamp.starts_with('\t')) stamp.remove_prefix(1);
                while (stamp.ends_with(' ') || stamp.ends_with('\t')) stamp.remove_suffix(1);
                int64_t seconds{};
                auto end=stamp.data()+stamp.size();
                auto parsed=std::from_chars(stamp.data(),end,seconds);
                if (parsed.ec!=std::errc{} || parsed.ptr!=end || seconds<started-2) continue;
            }
            auto [at,limit]=target.index.equal_range(key);
            if (at==limit) {
                target.sections.push_back(std::move(section));
            } else {
                *at->second=std::move(section);
                for (++at; at!=limit;) {
                    target.sections.erase(at->second);
                    at=target.index.erase(at);
                }
            }
            ++count;
        }
        if (count) {
            source.validate();
            target.dirty=true;
            target.save(false,exporting);
        }
        return count;
    }
    jstring get(JNIEnv* e,Text key,Text name) {
        auto* s=section(e,key,false);
        if (!s) return nullptr;
        auto i=s->values.find(lower(e,name));
        return i==s->values.end() ? nullptr : java(e,rawText(content(*i->second)));
    }
    // One edit batch owns the handle until save or discard. Section addresses
    // are stable: a batch can create sections and erase values, never drop sections.
    struct Delta {
        using Previous=std::optional<Text>;
        std::map<std::pair<Section*,Text>,Previous> originals;
        std::vector<Section*> created;

        void capture(Section& s,const Text& id) {
            auto [entry,first]=originals.try_emplace({&s,id});
            if (!first) return;
            auto old=s.values.find(id);
            if (old!=s.values.end()) entry->second=rawText(content(*old->second));
        }
        jobjectArray exportRows(JNIEnv* e) const {
            // Four slots per change: key, folded name, previous, final.
            // A null name denotes a new key. Empty names are default values.
            auto count=created.size()+originals.size();
            check(count<=INT32_MAX/4,"Registry delta too large");
            auto type=e->FindClass("java/lang/String");
            check(type,"String class unavailable");
            auto out=e->NewObjectArray(jsize(count*4),type,nullptr);
            check(out,"Cannot allocate registry delta");
            jsize pos=0;
            auto add=[&](View value) {
                auto item=java(e,value);
                e->SetObjectArrayElement(out,pos++,item);
                e->DeleteLocalRef(item);
                check(!e->ExceptionCheck(),"Cannot export registry change");
            };
            for (auto* s:created) {
                add(s->key);
                pos+=3;
            }
            for (const auto& [identity,prev]:originals) {
                auto& [s,id]=identity;
                add(s->key);
                add(id);
                if (prev) add(*prev); else ++pos;
                auto now=s->values.find(id);
                if (now!=s->values.end()) add(rawText(content(*now->second)));
                else ++pos;
            }
            return out;
        }
    };
    jobjectArray stage(JNIEnv* e,jobjectArray edits) {
        Delta delta;
        auto count=e->GetArrayLength(edits);
        check(count%3==0,"Invalid edit batch");
        for (jsize i=0;i<count;i+=3) {
            auto field=[&](int offset) {
                auto s=static_cast<jstring>(e->GetObjectArrayElement(edits,i+offset));
                check(!e->ExceptionCheck(),"Cannot read registry edit");
                return s;
            };
            auto k=field(0),n=field(1),v=field(2);
            check(k,"Missing registry key");
            auto size=sections.size();
            if (!n) section(e,text(e,k),true);
            else put(e,text(e,k),text(e,n),v,true,&delta);
            if (sections.size()!=size) delta.created.push_back(&sections.back());
            e->DeleteLocalRef(k);
            e->DeleteLocalRef(n);
            e->DeleteLocalRef(v);
        }
        return delta.exportRows(e);
    }
    bool put(JNIEnv* e,Text key,Text name,jstring raw,bool create,Delta* delta=nullptr) {
        auto* s=section(e,key,create && raw);
        if (!s) return false;
        auto id=lower(e,name);
        auto it=s->values.find(id);
        if (delta && (raw || it!=s->values.end())) delta->capture(*s,id);
        if (!raw) {
            if (it==s->values.end()) return false;
            s->body.erase(it->second);
            s->values.erase(it);
        } else {
            auto value=rawBytes(text(e,raw),eol);
            auto parsed=nameOf(value);
            check(parsed && lower(e,*parsed)==id,"Registry name mismatch");
            for (auto n=value.find('\n');n!=value.npos;n=value.find('\n',n+1)) {
                check(n>=eol.size() && value[n-eol.size()]=='\\' && n+1<value.size()
                      && (value[n+1]==' ' || value[n+1]=='\t'),"Invalid registry continuation");
            }
            if (it!=s->values.end()) {
                auto& line=*it->second;
                auto old=content(line);
                if (old==value) return false;
                line=value+line.substr(old.size());
            } else {
                auto pos=s->body.end();
                while (pos!=s->body.begin() && content(*std::prev(pos)).empty()) --pos;
                auto& before=pos==s->body.begin() ? s->header : *std::prev(pos);
                if (!before.ends_with('\n')) before+=eol;
                auto inserted=s->body.insert(pos,value+eol);
                s->values.emplace(id,inserted);
            }
        }
        if (s->link && id==u"symboliclinkvalue") {
            links.erase(lower(e,s->key));
            readLink(e,*s);
        }
        dirty=true;
        return true;
    }
    bool keyOp(JNIEnv* e,Text key,int op) {
        check(op>=1 && op<=3,"Invalid key removal operation");
        auto id=lower(e,op==1 ? resolve(e,key) : strip(key));
        check(!id.empty(),"Cannot remove root");
        auto prefix=id+u"\\";
        auto [first,last]=index.equal_range(id);
        if (op==1) {
            if (first==last) return false;
            for (auto it=first;it!=last;++it) {
                for (auto& line:it->second->body) {
                    auto l=content(line);
                    if (!l.empty() && !l.starts_with("#time=") && !l.starts_with("#class=")) return false;
                }
            }
            auto below=index.lower_bound(prefix);
            if (below!=index.end() && below->first.starts_with(prefix)) return false;
        }
        bool removed=false;
        auto erase=[&](auto it) {
            links.erase(it->first);
            sections.erase(it->second);
            removed=dirty=true;
            return index.erase(it);
        };
        while (first!=last) first=erase(first);
        if (op==3) {
            // A subtree can exist even if Wine omitted the parent section.
            auto child=index.lower_bound(prefix);
            while (child!=index.end() && child->first.starts_with(prefix)) child=erase(child);
        }
        return removed;
    }
    void validate() const {
        struct stat st{};
        int r=fstatat(dir.Get(),filename.c_str(),&st,AT_SYMLINK_NOFOLLOW);
        check(exists ? (!r && st.st_dev==identity.st_dev && st.st_ino==identity.st_ino &&
              st.st_size==identity.st_size && st.st_mtim.tv_sec==identity.st_mtim.tv_sec &&
              st.st_mtim.tv_nsec==identity.st_mtim.tv_nsec) : (r<0 && errno==ENOENT),
              "Registry changed on disk during edit");
    }
    void save(bool claimed=false,bool sharedStorage=false) {
        if (!dirty) {
            if (claimed) {
                std::lock_guard lock(commitLock);
                validate();
            }
            return;
        }
        string data=preamble;
        if (exists) data.reserve(identity.st_size);
        for (auto& s:sections) {
            if (!data.empty() && !data.ends_with('\n')) data+=eol;
            data+=s.header;
            for (auto& line:s.body) data+=line;
        }
        Output out(dir.Get());
        writeAll(out.get(),data.data(),data.size());
        std::lock_guard lock(commitLock);
        validate();
        struct stat replacement{};
        check(!fstat(out.get(),&replacement),"Cannot verify staged registry");
        if (sharedStorage) check(!fsync(out.get()),"Cannot sync saved registry");
        out.commit(filename,exists ? (identity.st_mode&0777) : 0600,!sharedStorage);
        identity=replacement;
        exists=true;
        dirty=false;
    }
};
NativeHandles<Registry, Resource::Registry> registries;
std::shared_ptr<Registry> registry(jlong h) {
    auto owner = registries.get(h);
    check(bool(owner),"Registry is closed");
    return owner;
}
}
}
using namespace winlite::files;
#define REG(name) Java_com_winlator_cmod_components_offline_WineRegistryFile_##name
#define ON_ERROR(value) catch(const std::exception& ex) {fail(e,ex.what());return value;}
extern "C" JNIEXPORT jlong JNICALL REG(nativeOpen)(JNIEnv* e,jclass,jbyteArray file,jboolean create) {
    try {return registries.create(e,path(e,file),create);} ON_ERROR(0)
}
extern "C" JNIEXPORT jstring JNICALL REG(nativeGet)(JNIEnv* e,jclass,jlong h,jstring k,jstring n) {
    try {return registry(h)->get(e,text(e,k),text(e,n));} ON_ERROR(nullptr)
}
extern "C" JNIEXPORT jboolean JNICALL REG(nativePut)(JNIEnv* e,jclass,jlong h,jstring k,jstring n,jstring v,jboolean create) {
    try {return registry(h)->put(e,text(e,k),text(e,n),v,create);} ON_ERROR(false)
}
extern "C" JNIEXPORT jboolean JNICALL REG(nativeKey)(JNIEnv* e,jclass,jlong h,jstring k,jint op) {
    try {return registry(h)->keyOp(e,text(e,k),op);} ON_ERROR(false)
}
extern "C" JNIEXPORT void JNICALL REG(nativeSave)(JNIEnv* e,jclass,jlong h,jboolean claimed) {
    try {registry(h)->save(claimed);} ON_ERROR()
}
extern "C" JNIEXPORT void JNICALL REG(nativeClose)(JNIEnv*,jclass,jlong h) {
    registries.take(h);
}

extern "C" JNIEXPORT jobjectArray JNICALL REG(nativeStage)(JNIEnv* e,jclass,jlong h,jobjectArray edits) {
    try {return registry(h)->stage(e,edits);} ON_ERROR(nullptr)
}

extern "C" JNIEXPORT jint JNICALL Java_com_winlator_cmod_container_SaveRegistry_sync(
        JNIEnv* e,jclass,jbyteArray from,jbyteArray to,jboolean exporting,jlong started) {
    try {
        check(started>=0,"Invalid session time");
        return Registry::syncProfile(e,path(e,from),path(e,to),exporting,started);
    } ON_ERROR(0)
}

extern "C" JNIEXPORT jstring JNICALL REG(formatValue)(JNIEnv* e,jclass,jstring name,jstring kind,
        jstring data,jbyteArray binaryData,jlong number) {
    try {
        auto line=valueHead(text(e,name));
        auto type=text(e,kind);
        if (type==u"dword") {
            char digits[9];
            snprintf(digits,sizeof digits,"%08x",unsigned(uint32_t(number)));
            line+="dword:";
            line+=digits;
        } else if (type==u"binary") {
            line+=hexLine(binaryData ? bytes(e,binaryData) : parseHex(text(e,data)));
        } else {
            auto value=text(e,data);
            if (type==u"expand_sz") line+="str(2):";
            else if (type==u"multi_sz") {line+="str(7):";value+=u'\0';}
            else if (type!=u"sz") return nullptr;
            line+="\""+escape(value)+"\"";
        }
        return java(e,rawText(line));
    } ON_ERROR(nullptr)
}
extern "C" JNIEXPORT jstring JNICALL REG(multiValue)(JNIEnv* e,jclass,jstring name,jobjectArray values) {
    try {
        auto line=valueHead(text(e,name))+"str(7):\"";
        auto n=e->GetArrayLength(values);
        for (jsize i=0;i<n;++i) {
            auto item=static_cast<jstring>(e->GetObjectArrayElement(values,i));
            check(!e->ExceptionCheck(),"Cannot read string list");
            line+=escape(text(e,item))+"\\0";
            e->DeleteLocalRef(item);
        }
        return java(e,rawText(line+"\""));
    } ON_ERROR(nullptr)
}
extern "C" JNIEXPORT jstring JNICALL REG(stringOf)(JNIEnv* e,jclass,jstring line) {
    try {
        auto raw=rawBytes(text(e,line),"\n");
        string_view s=raw;
        if (s.starts_with("@=")) s.remove_prefix(2);
        else {
            if (!s.starts_with('"')) return nullptr;
            auto end=endQuote(s,'"');
            if (end==s.npos || end+1>=s.size() || s[end+1]!='=') return nullptr;
            s.remove_prefix(end+2);
        }
        if (s.starts_with("str(2):")) s.remove_prefix(7);
        if (!s.starts_with('"')) return nullptr;
        auto end=endQuote(s,'"');
        if (end==s.npos || s.find_first_not_of(" \t\r\n\f\v",end+1)!=s.npos) return nullptr;
        return java(e,decode(s.substr(1,end-1)));
    } ON_ERROR(nullptr)
}
extern "C" JNIEXPORT jlong JNICALL REG(dwordOf)(JNIEnv* e,jclass,jstring line) {
    try {
        auto raw=rawBytes(text(e,line),"\n");
        auto pos=raw.rfind('=');
        if (pos==string::npos || strncasecmp(raw.c_str()+pos+1,"dword:",6)) return -1;
        string_view digits=string_view(raw).substr(pos+7);
        while (!digits.empty() && digits.front()<=' ') digits.remove_prefix(1);
        while (!digits.empty() && digits.back()<=' ') digits.remove_suffix(1);
        if (digits.starts_with('+')) digits.remove_prefix(1);
        uint32_t value{};
        auto result=std::from_chars(digits.data(),digits.data()+digits.size(),value,16);
        return result.ec==std::errc{} && result.ptr==digits.data()+digits.size() ? jlong(value) : -1;
    } ON_ERROR(-1)
}
