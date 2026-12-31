#pragma once
// Source policy for v2 projects with an explicit libraries object. No paths
// are resolved. Output still needs a full GLSL compiler and linking.
#include "shader_pipeline.h"
#include "shader_source.h"
#include <cstdint>
#include <map>
#include <utility>

namespace slyforge::packs::bounded {
using Name = std::string;
using View = std::string_view;

struct Site { unsigned file{}, line{}; size_t offset{}; };
struct Token { Name text; Site where; };
struct Unit { Name name, text; };
struct Cost {
    unsigned work{}, reads{}, loops{}, calls{};
    bool operator==(const Cost&) const = default;
};
struct Program {
    Pipeline pipeline;
    std::array<Name,12> files{};
    std::array<Name,4> prepared{};
    Cost guest, total;
};

inline constexpr Cost guestCap{8192,64,128,256};
inline constexpr Cost totalCap{16384,480,128,256};
inline bool alpha(char c) { return ('a'<=c && c<='z') || ('A'<=c && c<='Z') || c=='_'; }
inline bool digit(char c) { return '0'<=c && c<='9'; }
inline bool blank(char c) { return c==' ' || c=='\t'; }
inline Name normalized(View text, const char* file) {
    text=sourceFile(text,file);
    Name clean;
    clean.reserve(text.size());
    for (size_t i=0;i<text.size();++i)
        if (!(text[i]=='\n' && i && text[i-1]=='\r')) clean+=text[i]=='\r' ? '\n' : text[i];
    return clean;
}

struct Project {
    Program program;
    std::array<Unit,12> units{};
    std::map<Name,unsigned> ids;
    std::set<unsigned> used;
    unsigned scalars=0;
    [[noreturn]] void fail(Site site, View message) const {
        const auto& file=units.at(site.file);
        throw std::runtime_error(location(file.text,site.offset,file.name.c_str())+Name(message));
    }
    void require(bool test, Site site, View message) const { if (!test) fail(site,message); }
    void set(unsigned slot, const Name& name, View input) {
        program.files.at(slot)=name;
        units.at(slot)={name,normalized(input,name.c_str())};
    }
    void read(View vertex, View common, View fragment, const Pipeline& pipeline) {
        set(0,"pipeline.json","");
        set(1,"screen.vert",vertex);
        set(2,"common.glsl",common);
        set(3,"post.frag",fragment);
        require(pipeline.libraries.has_value(),{},"Expected an explicit libraries object");
        require(pipeline.libraries->size()<=8,{},"Use at most eight project libraries");
        unsigned id=4;
        for (auto& [key,text]:*pipeline.libraries) {
            require(libraryName(key),{},"Expected lib/name.glsl with UTF-8 text");
            require(text.find("\xef\xbb\xbf")==Name::npos,{},"Remove BOM inside library text");
            set(id,key,text);
            ids.emplace(key,id++);
        }
        program.pipeline=pipeline;
    }
    void charge(Cost& sum, Cost amount, unsigned multiplier, Site site, bool host=false) const {
        const Cost cap=host ? totalCap : guestCap;
        auto increment=[&](unsigned& field, unsigned unit, unsigned ceiling, const char* issue) {
            // Division before multiplication keeps the bound true on all targets.
            if (unit && multiplier>(ceiling-field)/unit) fail(site,issue);
            field+=multiplier*unit;
        };
        increment(sum.reads,amount.reads,cap.reads,host ? "Combined graph texture budget exceeded" : "Guest texture budget exceeded");
        increment(sum.loops,amount.loops,cap.loops,"Loop iteration budget exceeded");
        increment(sum.calls,amount.calls,cap.calls,"Function call budget exceeded");
        increment(sum.work,amount.work,cap.work,host ? "Combined graph work budget exceeded" : "Guest work budget exceeded");
    }
};

struct Lexed { std::vector<Token> includes, tokens; };
inline Lexed scan(const Project& project, unsigned id) {
    View s=project.units[id].text;
    Lexed result;
    size_t i=0, start=0;
    unsigned line=1;
    auto site=[&] { return Site{id,line,i}; };
    auto check=[&](bool ok,View why){project.require(ok,site(),why);};
    auto next=[&] { if (s[i++]=='\n') { start=i; ++line; } };
    auto peek=[&]() {return i<s.size() ? s[i] : '\0';};
    while(i<s.size()) {
        if (blank(peek()) || peek()=='\n') { next(); continue; }
        if (s.substr(i,2)=="//") { while(i<s.size() && peek()!='\n') next(); continue; }
        if (s.substr(i,2)=="/*") {
            auto end=s.find("*/",i+2);
            check(end!=s.npos,"Unclosed comment");
            while (i<end+2) next();
            continue;
        }
        const Site at=site();
        if (peek()=='#') {
            check(result.tokens.empty() && s.substr(start,i-start).find_first_not_of(" \t")==s.npos,
                  "Put each include on its own line before code");
            check(s.substr(i,8)=="#include","#include is the only directive");
            i+=8;
            check(blank(peek()),"Expected a space after #include");
            while (blank(peek())) ++i;
            check(peek()=='"',"Use a double-quoted library name");
            const size_t first=++i;
            while (i<s.size() && peek()!='"' && peek()!='\n') ++i;
            View name=s.substr(first,i-first);
            check(peek()=='"' && libraryName(name),"Expected lib/name.glsl");
            ++i;
            while (blank(peek())) ++i;
            check(i==s.size() || peek()=='\n',"Nothing may follow an include");
            result.includes.push_back({Name(name),at});
            continue;
        }
        const size_t first=i;
        if (alpha(peek())) {
            while (alpha(peek()) || digit(peek())) ++i;
            check(i-first<=64,"Identifier exceeds 64 characters");
        } else if (digit(peek()) || (peek()=='.' && i+1<s.size() && digit(s[i+1]))) {
            while (digit(peek())) ++i;
            if (peek()=='.') { ++i; while(digit(peek())) ++i; }
            if (peek()=='e' || peek()=='E') {
                ++i;
                if (peek()=='-' || peek()=='+') ++i;
                check(digit(peek()),"Malformed exponent");
                while (digit(peek())) ++i;
            }
            check(!alpha(peek()) && peek()!='.' && i-first<=32,"Malformed decimal literal");
        } else {
            check(View(".()[]{};,+-*/%?:=!&|<>").find(peek())!=s.npos,"Unsupported character");
            auto pair=s.substr(i,2);
            bool twice=false;
            for (auto p:{"++","--","+=","-=","*=","/=","==","!=","&&","||","<=",">="})
                if (p==pair) twice=true;
            i+=twice?2:1;
        }
        result.tokens.push_back({Name(s.substr(first,i-first)),at});
    }
    result.tokens.push_back({"",site()});
    return result;
}

inline bool type(View n) {
    return n=="int" || n=="float" || n=="vec2" || n=="vec3" || n=="vec4" || n=="bool";
}
inline bool builtin(View n) {
    static const std::set<View> names={"min","max","mix","step","smoothstep","clamp","abs","sign","sin","cos",
        "tan","asin","acos","atan","sqrt","inversesqrt","exp","exp2","log","log2","pow","round","floor","ceil",
        "fract","mod","normalize","length","distance","dot","reflect","refract","cross","radians","degrees"};
    return type(n) || names.contains(n);
}
inline const std::map<View,Cost> helpers={
    {"sfSample",{1,1}}, {"sfDepth",{1,1}}, {"sfWorld",{8,1}}, {"sfNormalAt",{32,4}},
    {"sfLightCount",{1}}, {"sfLightCapacity",{1}}, {"sfLampCount",{1}}, {"sfSceneWeather",{1}},
    {"sfLampPos",{2}}, {"sfLampColor",{2}}, {"sfIrradiance",{1024,54}},
    {"sfSkyMask",{16,1}}, {"sfWaterMask",{16,1}}, {"sfSkyUV",{16,1}}, {"sfWaterUV",{16,1}},
    {"sfSkyImage",{2,1}}, {"sfWaterImage",{2,1}}, {"sfHasSky",{1}}, {"sfHasWater",{1}}
};
inline bool safeName(View n) {
    if (n.empty() || !alpha(n[0]) || n.find("__")!=n.npos || builtin(n) || helpers.contains(n)) return false;
    for (auto prefix:{"gl_","cane","Cane","sfBound","SF_","texture","texelFetch","image","sampler","atomic","subpass"})
        if (n.starts_with(prefix)) return false;
    static const std::set<View> denied={"main","pixel","time","surface","camera","clipToWorld","vertexUV",
        "frameData","fragOutput","sceneTexture","depthTexture","colorIndex","depthIndex","indices","sfLoopLimit",
        "true","false","if","else","switch","case","discard","for","while","do","return","break","continue",
        "struct","in","out","inout","uniform","layout","buffer","shared","asm","const","attribute","varying"};
    return !denied.contains(n);
}
struct Call { Token name; unsigned count; };
struct Function {
    Site site{};
    Cost direct{}, total{};
    std::vector<Call> calls;
    unsigned mark=0, depth=0;
};
struct Variable {
    bool writable{};
    unsigned size{}, bound{};
    Name counter;
};

// Parser for the opt-in subset. Re-emit tokens from the checked grammar rather
// than handing directives, comments or preprocessor continuations to drivers.
class Stage {
    Project& project;
    bool vertex;
    std::set<unsigned> active, included;
    std::map<Name,Function> functions;
    std::vector<std::map<Name,Variable>> scopes{1};
    Function* function=nullptr;
    unsigned weight=1, serial=0, depth=0, line=1;
    std::vector<Token> tokens;
    size_t cursor=0;
    Name* output=nullptr;
    const Token& current() const { return tokens.at(cursor); }
    const Name& next() const { return current().text; }
    void check(bool ok, View why) const { project.require(ok,current().where,why); }
    void charge(Cost extra) {
        if (function) project.charge(function->direct,extra,weight,current().where);
        else project.charge(project.program.guest,extra,weight,current().where);
    }
    void write(View text) {
        check(output->size()+text.size()<=128*1024,"Generated shader exceeds 128 KiB");
        output->append(text);
    }
    Token take(bool emit=true) {
        auto t=current();
        check(!t.text.empty(),"Unexpected end of shader");
        charge({1});
        if (emit) {
            if(line<t.where.line) { write(Name(t.where.line-line,'\n')); line=t.where.line; }
            write(t.text); write(" ");
        }
        ++cursor;
        return t;
    }
    Token expect(View part, bool emit=true) {
        check(next()==part,Name("Expected '")+Name(part)+"'");
        return take(emit);
    }
    bool accept(View part) { if(next()!=part) return false; take(); return true; }
    const Variable* variable(const Name& n) const {
        for(auto it=scopes.rbegin();it!=scopes.rend();++it) {
            auto pos=it->find(n);
            if(pos!=it->end()) return &pos->second;
        }
        return nullptr;
    }
    Token declare(Variable value={},bool emit=true) {
        check(safeName(next()) && !variable(next()) && !functions.contains(next()),
              "Use a fresh non-reserved variable name");
        auto key=take(emit);
        scopes.back().emplace(key.text,std::move(value));
        return key;
    }
    unsigned natural(unsigned max, bool allowZero, bool emit=true) {
        const auto& text=next();
        check(!text.empty() && text.size()<=2 && (text.size()==1 || text.front()!='0') &&
              std::all_of(text.begin(),text.end(),digit),"Use a decimal integer literal");
        auto n=unsigned(text.back()-'0')+(text.size()==2?10u*unsigned(text.front()-'0'):0u);
        check(n<=max && (n || allowZero),"Array index or literal bound out of range");
        take(emit);
        return n;
    }
    void swizzle() {
        if (!accept(".")) return;
        auto& n=next();
        check(!n.empty() && n.size()<=4 && (n.find_first_not_of("xyzw")==n.npos ||
              n.find_first_not_of("rgba")==n.npos || n.find_first_not_of("stpq")==n.npos),
              "Invalid vector component");
        take();
    }
    void access(bool writing) {
        auto var=variable(next());
        check(var!=nullptr,"Unknown variable or reserved host resource");
        check(!writing || var->writable,"Loop indices and constants are read-only");
        take();
        if (var->size) {
            expect("[");
            if (auto index=variable(next())) {
                check(index->bound && index->bound<=var->size,"Use a loop index bounded by the array length");
                // Even if a shader compiler changed how it handles the visible
                // copy, only the private induction variable indexes storage.
                take(false);
                write(index->counter);
            } else natural(var->size-1,true);
            expect("]");
        }
        check(next()!="[","Only one-dimensional fixed arrays may be indexed");
        swizzle();
    }
    void call() {
        auto key=take();
        charge({0,0,0,1});
        if (auto it=helpers.find(key.text);it!=helpers.end()) {
            project.require(!vertex,key.where,"Sampling and lighting helpers require the fragment stage");
            charge(it->second);
        } else if (!builtin(key.text)) {
            project.require(safeName(key.text) && !variable(key.text),key.where,"Unsupported function or host binding");
            function->calls.push_back({key,weight});
        }
        expect("(");
        int arguments=0;
        if (!accept(")")) {
            do { expression(); ++arguments; } while(accept(","));
            expect(")");
        }
        if (key.text=="sfSceneWeather") project.require(arguments==0,key.where,"sfSceneWeather takes no arguments");
        const int expected=imageHelperArguments(key.text);
        project.require(expected<0 || arguments==expected,key.where,"Invalid sky or water helper argument count");
        swizzle();
    }
    void atom() {
        if (next()=="!" || next()=="-" || next()=="+") take();
        check(!next().empty(),"Missing expression");
        if (accept("(")) { expression(); expect(")"); swizzle(); }
        else if (digit(next()[0]) || (next()[0]=='.' && next().size()>1) ||
                 next()=="true" || next()=="false") take();
        else if (alpha(next()[0]) && tokens[cursor+1].text=="(") call();
        else if (!vertex && (next()=="pixel" || next()=="time")) { take(); swizzle(); }
        else access(false);
    }
    void expression() {
        check(++depth<=32,"Expression nesting exceeds 32");
        static const std::set<View> operators={"+","-","*","/","%","==","!=","&&","||","<","<=",">",">="};
        atom();
        while(operators.contains(next())) { take(); atom(); }
        if(accept("?")) { expression(); expect(":"); expression(); }
        --depth;
    }
    void local() {
        auto kind=take();
        auto name=declare({true,0,0,{}});
        if (accept("[")) {
            check(kind.text!="bool","Unsupported array element type");
            auto size=natural(16,false);
            unsigned lanes=kind.text.starts_with("vec") ? unsigned(kind.text.back()-'0') : 1;
            project.scalars+=lanes*size;
            check(project.scalars<=256,"At most 256 array scalars per shader program");
            scopes.back()[name.text].size=size;
            charge({lanes*size});
            expect("]");
            check(next()==";","Use one array declaration per statement without an initializer");
            write("="+kind.text+"["+std::to_string(size)+"](");
            for(unsigned i=0;i<size;++i) {
                if(i) write(",");
                write(kind.text+"(0)");
            }
            write(")");
        } else { expect("="); expression(); }
        expect(";");
    }
    void block() {
        check(scopes.size()<=16,"Block nesting exceeds 16");
        expect("{");
        scopes.emplace_back();
        while(!accept("}")) statement();
        scopes.pop_back();
    }
    void loop() {
        const auto at=take(false);
        expect("(",false); expect("int",false);
        scopes.emplace_back();
        const auto name=declare({},false);
        expect("=",false); expect("0",false); expect(";",false);
        expect(name.text,false); expect("<",false);
        const auto count=natural(8,false,false);
        expect(";",false);
        if (next()=="++") { take(false); expect(name.text,false); }
        else { expect(name.text,false); expect("++",false); }
        expect(")",false); expect("{",false);
        check(scopes.size()<=16,"Block nesting exceeds 16");
        charge({4*count,0,count});
        const auto counter="sfBound"+std::to_string(serial++);
        scopes.back()[name.text]={false,0,count,counter};
        if (line<at.where.line) { write(Name(at.where.line-line,'\n')); line=at.where.line; }
        write("for(int "+counter+"=0;"+counter+"<"+std::to_string(count)+";++"+counter+
              "){int "+name.text+"="+counter+"; ");
        // Iteration charging above bounds the product before multiplication.
        weight*=count;
        while(!accept("}")) statement();
        weight/=count;
        scopes.pop_back();
    }
    void statement() {
        check(!next().empty(),"Unclosed function or block");
        if (next()=="for") loop();
        else if (accept("if")) {
            expect("("); expression(); expect(")"); block();
            if (accept("else")) block();
        } else if (accept("return")) { expression(); expect(";"); }
        else if (type(next())) local();
        else {
            access(true);
            check(next()=="=" || next()=="+=" || next()=="-=" || next()=="*=" || next()=="/=",
                  "Expected an assignment");
            take(); expression(); expect(";");
        }
    }
    void global() {
        if (accept("const")) {
            check(next()=="int" || next()=="float","Only global scalar constants are allowed");
            take(); declare(); expect("="); accept("-");
            check(!next().empty() && (digit(next()[0]) || (next()[0]=='.' && next().size()>1)),
                  "Use a numeric literal for global constants");
            take(); expect(";");
            return;
        }
        check(type(next()),"Expected a function or constant declaration");
        const auto result=take().text;
        check(safeName(next()) && !functions.contains(next()) && !variable(next()),
              "Reserved name, duplicate function or overload");
        check(functions.size()<64,"At most 64 functions per stage");
        auto name=take();
        function=&functions[name.text];
        function->site=name.where;
        expect("(");
        scopes.emplace_back();
        std::vector<Name> args;
        if(!accept(")")) {
            do {
                check(type(next()) && args.size()<8,"Expected up to eight scalar or vector parameters");
                args.push_back(take().text);
                declare({true,0,0,{}});
            } while(accept(","));
            expect(")");
        }
        if (name.text=="sfVertex")
            check(vertex && name.where.file==1 && result=="vec2" && args==std::vector<Name>{"vec2"},
                  "Expected vec2 sfVertex(vec2 uv) in screen.vert");
        if (name.text=="sfShade")
            check(!vertex && name.where.file==3 && result=="vec3" && args==std::vector<Name>{"vec3","vec2"},
                  "Expected vec3 sfShade(vec3 rgb, vec2 uv) in post.frag");
        block();
        scopes.pop_back();
        function=nullptr;
    }
    void parse(unsigned id, Site from) {
        project.require(!active.contains(id),from,"Library include cycle");
        project.require(included.insert(id).second,from,"Library included twice in the same stage");
        project.require(active.size()<=4,from,"Use at most four nested library levels");
        if (id>=4) project.used.insert(id);
        active.insert(id);
        auto parsed=scan(project,id);
        for (const auto& inc:parsed.includes) {
            auto pos=project.ids.find(inc.text);
            project.require(pos!=project.ids.end(),inc.where,"Unknown project library "+inc.text);
            parse(pos->second,inc.where);
        }
        active.erase(id);
        tokens=std::move(parsed.tokens);
        cursor=0;
        line=1;
        write("\n#line 1 "+std::to_string(id)+"\n");
        while(!next().empty()) global();
        write("\n");
    }
    Cost evaluate(const Name& name, Site start, unsigned down=1) {
        auto it=functions.find(name);
        project.require(it!=functions.end(),start,"Unknown or missing function "+name);
        Function& fn=it->second;
        project.require(fn.mark!=1,start,"Recursive function "+name);
        project.require(down<=16,start,"Function call chain exceeds 16");
        if (fn.mark==2) {
            project.require(down+fn.depth-1<=16,start,"Function call chain exceeds 16");
            return fn.total;
        }
        fn.mark=1;
        fn.depth=1;
        fn.total=fn.direct;
        for(const auto& edge:fn.calls) {
            auto child=evaluate(edge.name.text,edge.name.where,down+1);
            project.charge(fn.total,child,edge.count,edge.name.where);
            fn.depth=std::max(fn.depth,1+functions.at(edge.name.text).depth);
        }
        fn.mark=2;
        return fn.total;
    }
public:
    Stage(Project& p, bool v):project(p),vertex(v) {}
    void build() {
        if (vertex) { output=&project.program.prepared[1]; parse(1,{1}); }
        else {
            output=&project.program.prepared[2]; parse(2,{2});
            output=&project.program.prepared[3]; parse(3,{3});
        }
        const Site root{vertex?1u:3u};
        const Name entry=vertex?"sfVertex":"sfShade";
        auto cost=evaluate(entry,root);
        project.charge(project.program.guest,cost,1,functions.at(entry).site);
        // Reject recursion and over-budget subgraphs in unused functions too.
        for(auto& [key,fn]:functions) if (!fn.mark)
            project.charge(project.program.guest,evaluate(key,fn.site),1,fn.site);
    }
};

inline Program prepare(View vertex, View common, View fragment, const Pipeline& pipeline) {
    Project p;
    p.read(vertex,common,fragment,pipeline);
    Stage(p,true).build();
    Stage(p,false).build();
    for(auto& [key,id]:p.ids)
        p.require(p.used.contains(id),{},"Remove or include unused library "+key);
    // Per-pixel static reservations for this revision of the fixed subgraphs.
    // 64 covers final presentation and one full lighting debug view.
    // Look: 1 + 6 + 4*2*(14*2 + 4 + 1). Lights: 2+2+4+4*6*2.
    // Bloom: nine primary reads plus 1+2*4+4*5+2+2 additional inputs.
    p.program.total=p.program.guest;
    p.charge(p.program.total,{1024,64},1,{},true);
    for(const auto& pass:p.program.pipeline.passes) {
        if(pass=="look") p.charge(p.program.total,{4096,271},1,{},true);
        else if(pass=="lights") p.charge(p.program.total,{2048,56},1,{},true);
        else if(pass=="bloom") p.charge(p.program.total,{1024,42},1,{},true);
        // Other operations are schema-validated unique host programs. They
        // cannot call guest code. The host enforces their own resource limits.
    }
    return std::move(p.program);
}
} // namespace slyforge::packs::bounded
