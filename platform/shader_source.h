#pragma once
#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>

namespace slyforge::packs {
inline constexpr size_t maxSourceBytes = 16 * 1024;
struct LoopSite { std::string first; };

// Only the v2 fragment stage receives the image bindings. Keep the v1
// identifier space untouched, including user functions with the same names.
inline constexpr int imageHelperArguments(std::string_view name) {
    if (name=="sfHasSky" || name=="sfHasWater") return 0;
    if (name=="sfSkyMask" || name=="sfWaterMask" || name=="sfSkyUV" ||
        name=="sfWaterUV" || name=="sfSkyImage" || name=="sfWaterImage") return 1;
    return -1;
}

// Keep editor line and UTF-16 column numbers even after a non-ASCII comment.
inline std::string location(std::string_view input, size_t at, const char* file) {
    size_t line = 1, column = 1;
    for (size_t i = 0; i < at; ++i) {
        const auto c = static_cast<unsigned char>(input[i]);
        if (c == '\r' || c == '\n') {
            if (c != '\n' || !i || input[i-1] != '\r') ++line;
            column = 1;
        } else if (c < 0x80 || c >= 0xc0) column += c >= 0xf0 ? 2 : 1;
    }
    return std::string(file) + ":" + std::to_string(line) + ":" + std::to_string(column) + ": ";
}

// The byte budget applies before consuming a single optional UTF-8 signature.
// Validate the comments too: loose sources do not pass through a JSON reader.
inline std::string_view sourceFile(std::string_view input, const char* file) {
    constexpr std::string_view bom = "\xef\xbb\xbf";
    if (input.size() > maxSourceBytes)
        throw std::runtime_error(location(input,0,file)+"Shader file exceeds 16 KiB including UTF-8 BOM");
    if (input.starts_with(bom)) input.remove_prefix(bom.size());
    if (input.starts_with(bom)) throw std::runtime_error(location(input,0,file)+"Repeated UTF-8 BOM");
    for (size_t i=0; i<input.size();) {
        const auto lead=static_cast<unsigned char>(input[i]);
        if (!lead) throw std::runtime_error(location(input,i,file)+"Invalid null character");
        if (lead<0x80) { ++i; continue; }
        const size_t width=lead<0xe0 ? 2 : lead<0xf0 ? 3 : 4;
        bool valid=lead>=0xc2 && lead<=0xf4 && i+width<=input.size();
        for (size_t j=1; valid && j<width; ++j) valid=(input[i+j]&0xc0)==0x80;
        if (valid) {
            const auto next=static_cast<unsigned char>(input[i+1]);
            // Exclude overlong sequences, UTF-16 surrogates and values > U+10FFFF.
            valid=!(lead==0xe0 && next<0xa0) && !(lead==0xed && next>=0xa0)
                && !(lead==0xf0 && next<0x90) && !(lead==0xf4 && next>=0x90);
        }
        if (!valid) throw std::runtime_error(location(input,i,file)+"Invalid UTF-8");
        i+=width;
    }
    return input;
}

// The shader contract exposes UVs, bounded read-only samples and an RGB return value.
// Reject declarations that can change the resource layout before invoking either driver.
inline std::string source(std::string_view input, const char* file="post.frag", LoopSite* stageLoop=nullptr, bool studioV2=false) {
    input=sourceFile(input,file);
    // GLSL accepts LF, CR and CRLF. Normalize only the compilation copy.
    std::string normalized;
    if (input.find('\r')!=input.npos) {
        for (size_t i=0;i<input.size();++i) {
            if (input[i]=='\n' && i && input[i-1]=='\r') continue;
            normalized+=input[i]=='\r'?'\n':input[i];
        }
        input=normalized;
    }
    size_t at=0;
    auto check=[&](bool ok,const char* why) {
        if (ok) return;
        throw std::runtime_error(location(input,at,file)+why);
    };
    constexpr std::string_view banned[] = {
        "layout","uniform","attribute","varying","buffer","shared","asm","coherent","volatile",
        "readonly","writeonly","in","out","inout","discard","main","while","for","sfLoopLimit","do","struct",
        "sampler","subroutine","frameData","caneImages","caneSamplers","sceneTexture","depthTexture",
        "caneLampData","caneWaterMap","caneWaterParams","caneWaterIndex","indices","colorIndex","depthIndex","fragOutput","vertexUV","texture","texelFetch"
    };
    auto word=[](char c){ return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'; };
    auto identifier=[&](std::string_view id) {
        if (studioV2 && imageHelperArguments(id)>=0)
            check(!std::string_view(file).ends_with(".vert"),"Sky and water helpers require the fragment stage");
        if(studioV2) check(!id.starts_with("cane") && !id.starts_with("Cane") &&
            !id.starts_with("texture") && !id.starts_with("texelFetch") &&
            id!="camera" && id!="surface", "Use a public sf helper instead of a host resource");
        check(!id.starts_with("gl_") && !id.starts_with("image") && !id.starts_with("atomic") &&
                !id.starts_with("sampler") && !id.starts_with("subpass"), "Unsupported shader resource");
        for (auto k:banned) check(k!=id,"Unsupported shader keyword");
    };
    LoopSite local;
    auto& used=stageLoop ? *stageLoop : local;
    std::string out;
    int braces=0,parens=0;
    for (size_t i=0;i<input.size();) {
        at=i;
        if (input.substr(i,2)=="//") {
            i=input.find_first_of("\r\n",i);
            if(i==input.npos) break;
            continue;
        }
        if (input.substr(i,2)=="/*") {
            auto end=input.find("*/",i+2);
            check(end!=input.npos,"Unclosed shader comment");
            for (;i<end+2;++i) out+=input[i]=='\n'?'\n':' ';
            continue;
        }
        auto ch=input[i];
        if (word(ch)) {
            auto start=i++;
            while(i<input.size()&&word(input[i])) ++i;
            auto id=input.substr(start,i-start);
            if (id=="for") {
                // One constant trip count per stage. The user's index is a
                // local copy, so even assigning to it cannot extend the loop.
                if (!used.first.empty())
                    throw std::runtime_error(location(input,at,file) +
                        "Only one bounded for loop per stage. common.glsl and post.frag share one loop. "
                        "Example: for (int i=0; i<4; ++i) { ... }\n" + used.first + "First loop in this stage.");
                check(braces>0 && !parens,"A bounded for loop must be inside a function");
                used.first=location(input,at,file);
                auto skip=[&]{ while(i<input.size() && std::string_view(" \t\r\n").find(input[i])!=input.npos) ++i; };
                auto take=[&](std::string_view part) {
                    skip();
                    if (input.substr(i,part.size())!=part) return false;
                    i+=part.size();
                    return true;
                };
                auto token=[&] {
                    skip();
                    size_t first=i;
                    while (i<input.size() && word(input[i])) ++i;
                    return input.substr(first,i-first);
                };
                constexpr auto syntax="Use for (int i=0; i<4; ++i) { ... } with a literal limit of 1..8";
                check(take("(") && token()=="int",syntax);
                auto name=token();
                check(!name.empty() && !(name.front()>='0' && name.front()<='9'),syntax);
                identifier(name);
                check(take("=") && token()=="0" && take(";") && token()==name && take("<"),syntax);
                auto count=token();
                check(count.size()==1 && count[0]>='1' && count[0]<='8' && take(";"),syntax);
                check((take("++") ? token()==name : token()==name && take("++")) && take(")") && take("{"),syntax);
                check(++braces<=16,"Shader nesting limit");
                out+="for(int sfLoopLimit=0;sfLoopLimit<";
                out+=count;
                out+=";++sfLoopLimit){int ";
                out+=name;
                out+="=sfLoopLimit;";
                out.append(std::count(input.begin()+start,input.begin()+i,'\n'),'\n');
                continue;
            }
            identifier(id);
            out+=id;
            continue;
        }
        check(std::string_view(" \t\r\n.(){};,+-*/%?:=!&|<>").find(ch)!=input.npos,
                "Unsupported character or preprocessor directive");
        if(ch=='{') ++braces;
        if(ch=='}') --braces;
        if(ch=='(') ++parens;
        if(ch==')') --parens;
        check(braces>=0 && braces<=16 && parens>=0 && parens<=64,"Unbalanced shader delimiters");
        out+=ch;
        ++i;
    }
    check(!braces && !parens,"Unclosed shader block");
    return out;
}
} // namespace slyforge::packs
