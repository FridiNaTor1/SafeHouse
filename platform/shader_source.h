#pragma once
#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>

namespace slyforge::packs {
// The shader contract exposes UVs, bounded read-only samples and an RGB return value.
// Reject declarations that can change the resource layout before invoking either driver.
inline std::string source(std::string_view input, const char* file="post.frag", bool* stageLoop=nullptr) {
    size_t at=0;
    auto check=[&](bool ok,const char* why) {
        if (ok) return;
        auto line=1+std::count(input.begin(),input.begin()+at,'\n');
        throw std::runtime_error(std::string(file)+":"+std::to_string(line)+": "+why);
    };
    check(input.size()<=16384, "Shader file exceeds 16 KiB");
    constexpr std::string_view banned[] = {
        "layout","uniform","attribute","varying","buffer","shared","asm","coherent","volatile",
        "readonly","writeonly","in","out","inout","discard","main","while","for","sfLoopLimit","do","struct",
        "sampler","subroutine","frameData","caneImages","caneSamplers","sceneTexture","depthTexture",
        "caneLampData","caneWaterMap","caneWaterParams","caneWaterIndex","indices","colorIndex","depthIndex","fragOutput","vertexUV","texture","texelFetch"
    };
    auto word=[](char c){ return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'; };
    auto identifier=[&](std::string_view id) {
        check(!id.starts_with("gl_") && !id.starts_with("image") && !id.starts_with("atomic") &&
                !id.starts_with("sampler") && !id.starts_with("subpass"), "Unsupported shader resource");
        for (auto k:banned) check(k!=id,"Unsupported shader keyword");
    };
    bool vertexLoop=false;
    bool& used=stageLoop ? *stageLoop : vertexLoop;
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
                check(!used && braces>0 && !parens,"Only one bounded for loop per stage");
                used=true;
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
