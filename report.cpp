#include "agent.hpp"
#include <ctime>
#include <random>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

static string cell(string text) {
    string out;
    for(char c:normalized(text)) {
        if(c=='|') out+='\\';
        out+=c;
    }
    return out;
}
string report(const fs::path& path,const string& title,const string& digest,const string& model,const Audit& audit) {
    std::ostringstream out;
    auto now=std::time(nullptr);
    out<<"# Отчёт о проверке требований\n\n## Паспорт прогона\n\n"
       <<"- Название: "<<title<<"\n- Файл: "<<path.filename().u8string()<<"\n- SHA-256: `"<<digest<<"`\n- Дата UTC: "
       <<std::put_time(std::gmtime(&now),"%Y-%m-%d %H:%M:%S")<<"\n- Модель: "<<model<<"\n- Версия агента: v2.1.0\n"
       <<"\n## Реестр требований\n\n| ID | ID документа | Место | Формулировка | Цитата |\n|---|---|---|---|---|\n";
    for(const auto& u:audit.units) {
        string doc=u.at("doc_id");
        out<<"| "<<u.at("id").get<string>()<<" | "<<cell(doc.empty()?"—":doc)<<" | "<<cell(u.at("location"))
           <<" | "<<cell(u.at("summary"))<<" | "<<cell(u.at("quote"))<<" |\n";
    }
    struct Finding {string id, owner; const json* item; int rank;};
    std::vector<Finding> findings;
    auto show=[&](const json& defects,const string& owner){
        for(const auto& d:defects) {
            string id="D"+std::to_string(findings.size()+1);
            string level=d.at("severity");
            findings.push_back({id,owner,&d,level=="критичный"?0:(level=="существенный"?1:2)});
            out<<"\n**"<<id<<" · "<<level<<" · "<<d.at("criterion").get<string>()<<"**\n\n"<<d.at("problem").get<string>()<<"\n";
            for(const auto& e:d.at("evidence")) out<<"\n> «"<<e.at("quote").get<string>()<<"» ("<<e.at("location").get<string>()<<")\n";
            out<<"\nЧто исправить: "<<d.at("fix").get<string>()<<"\n";
        }
    };
    out<<"\n## Проверка каждого требования\n";
    for(const auto& u:audit.units) {
        out<<"\n### "<<u.at("id").get<string>()<<" · "<<u.at("summary").get<string>()<<"\n\n"<<u.at("assessment").get<string>()<<"\n";
        show(u.at("defects"),u.at("id"));
    }
    out<<"\n## Проверка набора\n";
    show(audit.global.at("defects"),"набор");
    if(audit.global.at("defects").empty()) out<<"\nДополнительных межтребовательных дефектов агент не выявил.\n";
    std::stable_sort(findings.begin(),findings.end(),[](const Finding& a,const Finding& b){return a.rank<b.rank;});
    auto count=std::count_if(findings.begin(),findings.end(),[](const Finding& f){return f.rank==0;});
    out<<"\n## Сводка\n\nТребований: "<<audit.units.size()<<". Нарушений: "<<findings.size()<<". Критичных: "<<count<<".\n\n";
    for(const auto& f:findings) if(f.rank==0) out<<"- "<<f.id<<" ("<<f.owner<<"): "<<f.item->at("problem").get<string>()<<"\n";
    out<<"\n## Итог\n\n**Разработка.** "<<audit.global.at("development").get<string>()
       <<"\n\n**Тестирование.** "<<audit.global.at("testing").get<string>()<<"\n";
    if(!findings.empty()) out<<"\nВ первую очередь:\n\n";
    for(size_t i=0;i<std::min<size_t>(3,findings.size());++i)
        out<<"- "<<findings[i].id<<" ("<<findings[i].owner<<"): "<<findings[i].item->at("fix").get<string>()<<"\n";
    if(!findings.empty()) out<<"\n## Вопросы для согласования\n\n";
    for(const auto& f:findings)
        out<<"- **"<<f.id<<"** · "<<f.item->at("question").get<string>()<<"\n";
    return out.str();
}

void save_report(const fs::path& output,const string& body) {
    if(!output.parent_path().empty()) fs::create_directories(output.parent_path());
    fs::path temp=output;
    temp+="."+std::to_string(std::random_device{}())+".tmp";
    try {
        std::ofstream file(temp,std::ios::binary);
        file.exceptions(std::ios::failbit|std::ios::badbit);
        file<<body;
        file.close();
#ifdef _WIN32
        require(MoveFileExW(temp.c_str(),output.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH),"Не удалось сохранить отчёт.");
#else
        fs::rename(temp,output);
#endif
    } catch(...) {
        std::error_code ignored;
        fs::remove(temp,ignored);
        throw;
    }
}

