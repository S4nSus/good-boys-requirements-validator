#include "agent.hpp"
#include <cstdint>
#include <codecvt>
#include <locale>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/evp.h>
#endif

// Stable PDFium public C API. The document keeps the backing bytes alive.
extern "C" {
void FPDF_InitLibrary();
void FPDF_DestroyLibrary();
void* FPDF_LoadMemDocument64(const void*, size_t, const char*);
void FPDF_CloseDocument(void*);
int FPDF_GetPageCount(void*);
void* FPDF_LoadPage(void*, int);
void FPDF_ClosePage(void*);
void* FPDFText_LoadPage(void*);
void FPDFText_ClosePage(void*);
int FPDFText_CountChars(void*);
int FPDFText_GetText(void*, int, int, unsigned short*);
}

string read_file(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    require(bool(input), "Не удалось открыть " + path.u8string());
    std::ostringstream data;
    data << input.rdbuf();
    require(!input.bad(), "Ошибка чтения " + path.u8string());
    return data.str();
}

static void add_lines(Lines& rows, const string& body, const string& prefix) {
    std::istringstream in(body);
    string line;
    int n = 0;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        rows.push_back({prefix + std::to_string(++n), line});
    }
}

static Lines pdf_lines(const string& bytes) {
    struct Library {
        Library() { FPDF_InitLibrary(); }
        ~Library() { FPDF_DestroyLibrary(); }
    } library;
    using Handle = std::unique_ptr<void, void(*)(void*)>;
    Handle doc(FPDF_LoadMemDocument64(bytes.data(), bytes.size(), nullptr), FPDF_CloseDocument);
    require(bool(doc), "Не удалось открыть PDF. Проверьте файл и защиту паролем.");
    Lines rows;
    for (int i = 0; i < FPDF_GetPageCount(doc.get()); ++i) {
        Handle page(FPDF_LoadPage(doc.get(), i), FPDF_ClosePage);
        require(bool(page), "Ошибка чтения страницы PDF.");
        Handle text(FPDFText_LoadPage(page.get()), FPDFText_ClosePage);
        require(bool(text), "Ошибка извлечения текста.");
        int count = FPDFText_CountChars(text.get());
        require(count >= 0, "Ошибка подсчёта символов PDF.");
        std::vector<unsigned short> buffer(size_t(count) * 2 + 1);
        int size = FPDFText_GetText(text.get(), 0, count, buffer.data());
        string body;
        if (size > 1) {
            std::u16string utf16(buffer.begin(), buffer.begin() + size - 1);
            body = std::wstring_convert<std::codecvt_utf8_utf16<char16_t>,char16_t>{}.to_bytes(utf16);
        }
        require(!normalized(body).empty(), "Страница " + std::to_string(i+1) + " без текста. Требуется OCR.");
        add_lines(rows, body, "стр. " + std::to_string(i+1) + ", строка ");
    }
    return rows;
}

Lines read_document(const fs::path& path, const string& bytes) {
    string ext = path.extension().u8string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c){ return std::tolower(c); });
    Lines rows;
    if (ext == ".pdf") rows = pdf_lines(bytes);
    else {
        require(ext == ".md" || ext == ".txt", "Поддерживаются PDF, MD и TXT.");
        add_lines(rows, bytes.substr(bytes.compare(0,3,"\xEF\xBB\xBF")==0 ? 3 : 0), "строка ");
    }
    require(std::any_of(rows.begin(), rows.end(), [](const Line& l){return !normalized(l.text).empty();}), "Документ пуст.");
    return rows;
}

string sha256(const string& bytes) {
    unsigned char digest[32]{};
#ifdef _WIN32
    BCRYPT_ALG_HANDLE alg = nullptr;
    require(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)==0, "SHA-256 недоступен.");
    auto status = BCryptHash(alg, nullptr, 0, (PUCHAR)bytes.data(), static_cast<ULONG>(bytes.size()), digest, 32);
    BCryptCloseAlgorithmProvider(alg, 0);
    require(status == 0, "Ошибка SHA-256.");
#else
    require(EVP_Digest(bytes.data(), bytes.size(), digest, nullptr, EVP_sha256(), nullptr)==1, "Ошибка SHA-256.");
#endif
    std::ostringstream out;
    for (auto byte : digest) out << std::hex << std::setw(2) << std::setfill('0') << int(byte);
    return out.str();
}

