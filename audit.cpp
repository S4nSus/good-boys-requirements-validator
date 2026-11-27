#include "agent.hpp"

static const string extract_prompt = R"(Выдели все самостоятельные нормативные утверждения с началом в строках target включительно. source содержит полный документ с нумерацией с 1. Учитывай цели, условия, таблицы, интеграции, примеры контрактов и критерии приёмки. Шаблоны чек-листа и пустые поля не являются обязанностями продукта. Разделяй несколько независимо проверяемых обязанностей в одной строке. Не обрезай условия, определяющие поведение. Верни {"requirements":[{"start":1,"end":1,"quote":"дословный непрерывный фрагмент","doc_id":"исходный номер в этом пункте или пустая строка","summary":"краткая обязанность"}]}. Диапазон строк должен в точности охватывать цитату. Сохраняй разметку Markdown внутри цитаты. Допустима замена переносов строк пробелами.)";
static const string defect_format = R"( Формат дефекта: {"kind":"conflict|gap|other","criterion":"критерий","severity":"критичный|существенный|малый","problem":"дефект и последствия","fix":"что уточнить или исправить","question":"конкретный вопрос к владельцу требования","evidence":[{"start":1,"end":1,"quote":"дословный фрагмент"}]}. Укажи минимальный диапазон строк. Для противоречия обязателен kind=conflict и нужны обе различные цитаты. Для пробела процитируй место, где недостаёт условия. Не придумывай обязательных чисел или внешних требований. Оставляй положительные результаты без дефекта. Критичный дефект означает, что два исполнителя могут получить несовместимые результаты для основного сценария.)";
static const string local_prompt = R"(Оцени каждый ID из batch с учётом полного документа по однозначности, проверяемости, полноте, атомарности, необходимости, реализуемости и независимости от реализации. Если нужны внешние данные, укажи ограничение оценки. Верни {"reviews":[{"id":"R001","assessment":"конкретное обоснование оценки","defects":[]}]}. Хотя бы одна цитата каждого замечания относится к оцениваемому требованию.)" + defect_format;
static const string global_prompt = R"(Оцени набор в целом: согласованность чисел и терминов, полнота сценариев, контрактов и связей, совместная реализуемость, дублирование, прослеживаемость. Сопоставь бизнес-правила, критерии приёмки, API и примеры ответов. Отличай явное расхождение от отсутствия правила. Не повторяй ранее учтённые дефекты, перечисленные в reviewed. Верни {"defects":[],"development":"решение о начале разработки и основания с ID","testing":"решение о начале тестирования и основания с ID"}.)" + defect_format;

static string field(const json& j,const char* name) {
    auto value=j.at(name).get<string>();
    require(!normalized(value).empty(),string("Пустое поле ")+name);
    return value;
}
static const json& array_field(const json& j,const char* name) {
    const auto& a=j.at(name);
    require(a.is_array(), string("Ожидался список ")+name);
    return a;
}
static json citation(const json& j,const Lines& lines) {
    require(j.at("start").is_number_integer() && j.at("end").is_number_integer(),"Нужны целые номера строк.");
    long long a=j.at("start"), b=j.at("end");
    require(a>=1 && b>=a && b<=static_cast<long long>(lines.size()),"Диапазон за пределами документа.");
    auto quote=normalized(field(j,"quote"));
    auto excerpt=[&](long long first,long long last){
        string text;
        for(auto i=first;i<=last;++i) text+=lines[i-1].text+" ";
        return normalized(text);
    };
    require(excerpt(a,b).find(quote)!=string::npos,"Цитата отсутствует в указанном диапазоне.");
    if(a<b) require(excerpt(a+1,b).find(quote)==string::npos && excerpt(a,b-1).find(quote)==string::npos,"Сузь диапазон цитаты.");
    string where=lines[a-1].location;
    if(a!=b) where+=" — "+lines[b-1].location;
    return {{"start",a},{"end",b},{"quote",quote},{"location",where}};
}
static json defects(const json& j,const Lines& lines,const json* unit=nullptr) {
    json out=json::array();
    for(const auto& d:array_field(j,"defects")) {
        auto severity=field(d,"severity");
        require(severity=="критичный" || severity=="существенный" || severity=="малый","Недопустимая критичность.");
        auto kind=field(d,"kind");
        require(kind=="conflict" || kind=="gap" || kind=="other","Недопустимый вид дефекта.");
        json refs=json::array();
        std::set<string> unique_quotes;
        bool relevant=false;
        for(const auto& raw:array_field(d,"evidence")) {
            auto e=citation(raw,lines);
            unique_quotes.insert(e.at("quote").get<string>());
            if(!unit || (e["start"]<=unit->at("end") && e["end"]>=unit->at("start"))) relevant=true;
            refs.push_back(e);
        }
        require(relevant,"Добавь цитату проверяемого требования.");
        require(kind!="conflict" || unique_quotes.size()>=2,"Для конфликта укажи обе различные цитаты.");
        out.push_back({{"kind",kind},{"criterion",field(d,"criterion")},{"severity",severity},{"evidence",refs},{"question",field(d,"question")},
                       {"problem",field(d,"problem")},{"fix",field(d,"fix")}});
    }
    return out;
}
template<class Validate>
static json checked(const Ask& ask,string task,const json& data,Validate validate) {
    for(int attempt=1;;++attempt) {
        auto text=ask(task,data);
        try { return validate(json::parse(text)); }
        catch(const std::exception& e) {
            if(attempt==3) throw std::runtime_error("Ответ модели не прошёл проверку: "+string(e.what()));
            task+=" Исправь формат ответа. Ошибка проверки: "+string(e.what());
        }
    }
}
Audit audit(const Lines& lines,const Ask& ask) {
    json source=json::array(), units=json::array();
    for(size_t i=0;i<lines.size();++i) {
        source.push_back({{"line",i+1},{"text",lines[i].text}});
    }
    for(size_t start=1;start<=lines.size();start+=40) {
        auto end=std::min(start+39,lines.size());
        std::cerr<<"[1/3] Строки "<<start<<"–"<<end<<" из "<<lines.size()<<"\n";
        auto batch=checked(ask,extract_prompt,{{"source",source},{"target",{start,end}}},[&](const json& j){
            json out=json::array();
            for(const auto& item:array_field(j,"requirements")) {
                auto u=citation(item,lines);
                require(u["start"]>=start && u["start"]<=end,"Начало цитаты вне target.");
                auto doc_id=item.at("doc_id").get<string>();
                if(!doc_id.empty()) {
                    auto n=u.at("start").get<size_t>()-1;
                    string paragraph=lines[n].text;
                    while(n>0 && !normalized(lines[n-1].text).empty() && paragraph.find(doc_id)==string::npos)
                        paragraph=lines[--n].text+" "+paragraph;
                    require(paragraph.find(doc_id)!=string::npos,"Номер отсутствует в исходном пункте.");
                }
                u["doc_id"]=doc_id;
                u["summary"]=field(item,"summary");
                bool duplicate=std::any_of(out.begin(),out.end(),[&](const json& x){
                    return x["start"]==u["start"] && x["end"]==u["end"] && x["quote"]==u["quote"];
                });
                require(!duplicate,"Повтор одной цитаты в реестре.");
                out.push_back(u);
            }
            return out;
        });
        std::stable_sort(batch.begin(),batch.end(),[](const json& a,const json& b){return a["start"]<b["start"];});
        for(auto& u:batch) {
            std::ostringstream id;
            id<<"R"<<std::setw(3)<<std::setfill('0')<<units.size()+1;
            u["id"]=id.str();
            units.push_back(u);
        }
    }
    require(!units.empty(),"Модель не выделила требований.");
    for(size_t offset=0;offset<units.size();offset+=8) {
        auto end=std::min(offset+8,units.size());
        std::cerr<<"[2/3] Требования "<<offset+1<<"–"<<end<<" из "<<units.size()<<"\n";
        json batch(units.begin()+offset,units.begin()+end);
        auto reviews=checked(ask,local_prompt,{{"source",source},{"batch",batch}},[&](const json& j){
            const auto& rows=array_field(j,"reviews");
            require(rows.size()==batch.size(),"Нужна одна оценка на ID.");
            json out=json::object();
            for(const auto& u:batch) {
                auto it=std::find_if(rows.begin(),rows.end(),[&](const json& r){return r.at("id")==u["id"];});
                require(it!=rows.end(),"Нет оценки для "+u["id"].get<string>());
                out[u["id"].get<string>()]={{"assessment",field(*it,"assessment")},{"defects",defects(*it,lines,&u)}};
            }
            return out;
        });
        for(size_t i=offset;i<end;++i) units[i].update(reviews.at(units[i]["id"].get<string>()));
    }
    std::cerr<<"[3/3] Перекрёстная проверка документа\n";
    json reviewed=json::array();
    for(const auto& u:units) {
        json problems=json::array();
        for(const auto& d:u["defects"]) problems.push_back(d["problem"]);
        reviewed.push_back({{"id",u["id"]},{"line",u["start"]},{"summary",u["summary"]},{"defects",problems}});
    }
    auto global=checked(ask,global_prompt,{{"source",source},{"reviewed",reviewed}},[&](const json& j){
        return json{{"development",field(j,"development")},{"testing",field(j,"testing")},{"defects",defects(j,lines)}};
    });
    return {units,global};
}

