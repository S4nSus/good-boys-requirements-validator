#pragma once
#include "json.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using std::string;
using json = nlohmann::json;
using Ask = std::function<string(const string&, const json&)>;
struct Line { string location, text; };
using Lines = std::vector<Line>;
struct Settings {
    string provider, model, key;
    unsigned short port = 0;
};
struct Audit { json units, global; };
inline void require(bool ok, const string& message) {
    if (!ok) throw std::runtime_error(message);
}
inline string normalized(const string& text) {
    std::istringstream in(text);
    string word, result;
    while (in >> word) {
        if (!result.empty()) result += ' ';
        result += word;
    }
    return result;
}
string read_file(const fs::path&);
Lines read_document(const fs::path&, const string&);
string sha256(const string&);
Settings settings(const fs::path&);
Ask language_model(const Settings&, string& reported_model);
Ask session_model(const fs::path&, string& reported_model);
Audit audit(const Lines&, const Ask&);
string report(const fs::path&, const string&, const string&, const string&, const Audit&);
void save_report(const fs::path&, const string&);

