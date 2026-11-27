#include "agent.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
int wmain(int argc,wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
#else
int main(int argc,char** argv) {
#endif
    try {
        bool session=argc==5 && fs::path(argv[3])=="--session";
        if(argc!=3 && !session) {
            std::cerr<<"validator <requirements.md|pdf|txt> <report.md> [--session <new-directory>]\n";
            return 2;
        }
        fs::path input=argv[1], output=argv[2];
        string ext=output.extension().u8string();
        std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char c){return std::tolower(c);});
        require(ext==".md","Отчёт должен иметь расширение .md.");
        require(!(fs::exists(output) && fs::equivalent(input,output)),"Вход и выход должны различаться.");
        auto bytes=read_file(input);
        auto rows=read_document(input,bytes);
        string reported_model, transport;
        Ask ask;
        if(session) {
            ask=session_model(fs::path(argv[4]),reported_model);
            transport="обмен JSON с активной сессией модели";
        } else {
            auto cfg=settings(fs::absolute(argv[0]).parent_path()/".env");
            reported_model=cfg.model;
            ask=language_model(cfg,reported_model);
            transport=cfg.provider=="local" ? "локальный HTTP-интерфейс" : "Gemini API";
        }
        auto result=audit(rows,ask);
        string title=input.stem().u8string();
        for(const auto& row:rows) {
            string line=normalized(row.text);
            if(line.empty()) continue;
            if(line.rfind("# ",0)==0) title=line.substr(2);
            else if(input.extension()==".pdf" && line.size()<200) title=line;
            break;
        }
        auto model=reported_model+" ("+transport+")";
        save_report(output,report(input,title,sha256(bytes),model,result));
        std::cout<<"Отчёт сохранён: "<<fs::absolute(output).u8string()<<"\n";
    } catch(const std::exception& e) {
        std::cerr<<"Ошибка: "<<e.what()<<"\n";
        return 1;
    }
    return 0;
}

