#include "exporting.h"

#include <algorithm>
#include <chrono>
#include <filesystem>

#include "child_process.h"
#include "file_store.h"
#include "file_system.h"
#include "html_text.h"
#include "paths.h"
#include "textutil.h"
#include "unicode.h"
#include "zip.h"

namespace ded::exporting {
namespace {

using std::filesystem::path;

constexpr std::chrono::seconds kOfficePatience{120};

// ------------------------------------------------------------ RTF
void append_rtf(Bytes& out, char32_t ch) {
    if (ch == U'\\' || ch == U'{' || ch == U'}') {
        out += '\\';
        out += static_cast<char>(ch);
    } else if (ch == U'\t') {
        out += "\\tab ";
    } else if (ch < 128) {
        out += static_cast<char>(ch);
    } else if (ch > 0xFFFF) {
        append_rtf(out, 0xD800 + ((ch - 0x10000) >> 10U));
        append_rtf(out, 0xDC00 + ((ch - 0x10000) & 0x3FFU));
    } else {  // a signed number of 16 bits, and "?" for programs that do not know Unicode
        out += "\\u" + std::to_string(static_cast<int>(ch) - (ch > 32767 ? 65536 : 0)) + "?";
    }
}

// ------------------------------------------------------------ DOCX
constexpr const char* kContentTypes =
    R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">)"
    R"(<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>)"
    R"(<Default Extension="xml" ContentType="application/xml"/>)"
    R"(<Override PartName="/word/document.xml" )"
    R"(ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/>)"
    R"(</Types>)";
constexpr const char* kRelations =
    R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">)"
    R"(<Relationship Id="rId1" )"
    R"(Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" )"
    R"(Target="word/document.xml"/></Relationships>)";
constexpr const char* kDocumentStart =
    R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main"><w:body>)";
constexpr const char* kDocumentEnd =
    R"(<w:sectPr><w:pgSz w:w="11906" w:h="16838"/>)"
    R"(<w:pgMar w:top="1134" w:right="850" w:bottom="1134" w:left="1134" w:header="708" )"
    R"(w:footer="708" w:gutter="0"/></w:sectPr></w:body></w:document>)";
constexpr const char* kParagraph =
    R"(<w:p><w:pPr><w:spacing w:after="0" w:line="240" w:lineRule="auto"/></w:pPr>)";
constexpr const char* kRun =
    R"(<w:r><w:rPr><w:rFonts w:ascii="Courier New" w:hAnsi="Courier New" w:cs="Courier New"/>)"
    R"(<w:sz w:val="20"/></w:rPr>)";

bool is_allowed_in_xml(char32_t ch) {
    return ch == U'\t' || ch == U'\n' || (ch >= U' ' && ch != 0xFFFE && ch != 0xFFFF);
}

void append_paragraph(Bytes& out, TextView line) {
    out += kParagraph;
    for (size_t at = 0; at <= line.size();) {
        const size_t end = std::min(line.find(U'\t', at), line.size());
        if (at > 0) {
            out += std::string(kRun) + "<w:tab/></w:r>";
        }
        if (end > at) {
            out += std::string(kRun) + R"(<w:t xml:space="preserve">)" +
                   unicode::to_utf8(html::escape(line.substr(at, end - at), false)) + "</w:t></w:r>";
        }
        at = end + 1;
    }
    out += "</w:p>";
}

// ------------------------------------------------------------ PDF
std::optional<path> find_office() {
    for (const char* name : {"soffice", "libreoffice", "lowriter"}) {
        if (auto found = process::find(name)) {
            return found;
        }
    }
    std::vector<path> places{"/Applications/LibreOffice.app/Contents/MacOS/soffice"};
    if (const auto programs = paths::variable("ProgramFiles")) {
        places.push_back(*programs / "LibreOffice" / "program" / "soffice.exe");
    }
    for (const path& place : places) {
        if (paths::find(place)) {
            return place;
        }
    }
    return std::nullopt;
}

// A private folder, deleted with everything in it
class TemporaryFolder {
  public:
    TemporaryFolder() : path_(files::sys::create_temporary_folder(paths::temporary_folder())) {}
    TemporaryFolder(const TemporaryFolder&) = delete;
    TemporaryFolder& operator=(const TemporaryFolder&) = delete;
    ~TemporaryFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }
    const std::filesystem::path& path() const { return path_; }

  private:
    std::filesystem::path path_;
};

std::string to_url(const path& file) {
    const Bytes name = unicode::to_utf8(paths::to_text(file.generic_string()));
    std::string out = name.starts_with('/') ? "file://" : "file:///";
    for (const char ch : name) {
        const bool plain = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                           ByteView("/:-_.~").find(ch) != ByteView::npos;
        static constexpr const char* kDigits = "0123456789ABCDEF";
        const auto byte = static_cast<unsigned char>(ch);
        out += plain ? std::string(1, ch) : std::string{'%', kDigits[byte >> 4U], kDigits[byte & 15U]};
    }
    return out;
}

}  // namespace

Text without_broken_bytes(TextView text) {
    Text out(text);
    std::replace_if(
        out.begin(), out.end(), [](char32_t ch) { return ch >= 0xD800 && ch <= 0xDFFF; }, U'\uFFFD');
    return out;
}

Bytes to_html(TextView text, TextView title) {
    const auto escaped = [](TextView part) {
        return unicode::to_utf8(html::escape(without_broken_bytes(part), true));
    };
    return "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\">\n<title>" + escaped(title) +
           "</title>\n"
           "<style>body{margin:2em;background:#fff;color:#111}"
           "pre{font-family:Consolas, 'DejaVu Sans Mono', 'Courier New', monospace;"
           "font-size:11pt;line-height:1.25;white-space:pre-wrap}</style>\n"
           "</head><body><pre>" +
           escaped(text) + "</pre></body></html>\n";
}

Bytes to_rtf(TextView text) {
    Bytes out = R"({\rtf1\ansi\ansicpg1252\uc1\deff0{\fonttbl{\f0\fmodern Courier New;}}\f0\fs20 )";
    for (const char32_t ch : without_broken_bytes(text)) {
        if (ch == U'\n') {
            out += "\\par\n";
        } else {
            append_rtf(out, ch);
        }
    }
    return out + "}";
}

Bytes to_docx(TextView text) {
    Text clean = without_broken_bytes(text);
    std::erase_if(clean, [](char32_t ch) { return !is_allowed_in_xml(ch); });
    Bytes document = kDocumentStart;
    for (const Text& line : textutil::split_lines(clean)) {
        append_paragraph(document, line);
    }
    document += kDocumentEnd;
    return zip::pack({{"[Content_Types].xml", kContentTypes},
                      {"_rels/.rels", kRelations},
                      {"word/document.xml", std::move(document)}});
}

Bytes to_pdf(TextView text) {
    const auto office = find_office();
    if (!office) {
        throw NoOffice();
    }
    const TemporaryFolder folder;
    const path source = folder.path() / "document.docx";
    files::write_private(source, to_docx(text));
    // With settings of its own: an open window of LibreOffice would swallow the command
    const auto result = process::run({*office, "-env:UserInstallation=" + to_url(folder.path() / "settings"),
                                      "--headless", "--convert-to", "pdf", "--outdir", folder.path(), source},
                                     {.patience = kOfficePatience});
    const path converted = folder.path() / "document.pdf";
    if (!result || result->exit_code != 0 || !paths::find(converted)) {
        throw Error("LibreOffice could not convert the text");
    }
    return files::read(converted).data;
}

}  // namespace ded::exporting
