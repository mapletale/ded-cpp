// The reading mode, export and printing.
#include "books.h"
#include "editor.h"
#include "exporting.h"
#include "i18n.h"
#include "paths.h"
#include "printing.h"
#include "reader.h"
#include "unicode.h"

namespace ded {
namespace {

using std::filesystem::path;

Text error_text(const std::system_error& error) {
    return unicode::from_utf8(error.code().message());
}

// The selection or the whole text
Text text_to_export(const Document& doc) {
    return doc.has_selection() ? doc.selection_text() : doc.buffer.text();
}

}  // namespace

// ------------------------------------------------------------ books
void Editor::read_book_file(const path& file, std::optional<Encoding> encoding) {
    if (texts_.empty()) {
        cmd_new();  // dialogs need a background
    }
    path name = file;
    Bytes data;
    try {
        data = files::read(file).data;
        if (crypt::is_encrypted(data)) {
            data = unlock(data, paths::base_name(file), {}).plain;
            name = syntax::without_age(file);
        }
    } catch (const crypt::Error& error) {
        tell(paths::base_name(file), error);
        return;
    } catch (const std::system_error& error) {
        ui_.message(say("Error"), say("Cannot open file:\n%s\n%s", paths::to_text(file), error_text(error)),
                    true);
        return;
    }
    show_book(file, name, data, encoding);
}

// The place in the book is remembered for the file, the format is known by the name.
void Editor::show_book(const path& file, const path& name, ByteView data, std::optional<Encoding> encoding) {
    busy(say("Opening the book..."));
    message_.reset();
    books::Book book;
    try {
        book = books::read(name, data, encoding);
    } catch (const books::Error& error) {
        ui_.message(say("Reading mode"),
                    say("Cannot open the book:\n%s\n%s", paths::base_name(name), error.what()), true);
        return;
    }
    const path key = file.empty() ? path() : paths::absolute(file);
    const auto settings = [this] {
        return std::tuple(config_.reader_justify, config_.reader_width, config_.reader_pages);
    };
    const auto before = settings();
    const Position place =
        read_book(ui_, book, key.empty() ? std::nullopt : state_.book_position(key), config_);
    if (!key.empty()) {
        state_.set_book_position(key, place);
        state_.save();
    }
    if (settings() != before) {
        config_.save();
    }
}

void Editor::cmd_open_book() {
    if (const auto file = ui_.choose_file({say("Open book"), folder_of_text()})) {
        read_book_file(*file);
    }
}

void Editor::cmd_read_book() {
    const Buffer& buffer = doc().buffer;
    if (const auto entry = paths::find(buffer.path);
        !buffer.path.empty() && entry && !entry->folder && !buffer.modified() && !buffer.lock) {
        read_book_file(buffer.path, buffer.format.encoding);
        return;
    }
    const path name = buffer.path.empty() ? path("untitled.txt") : syntax::without_age(buffer.path);
    show_book(buffer.path, name, unicode::to_utf8(buffer.text()), Encoding::utf8);
}

// ------------------------------------------------------------ export
void Editor::cmd_export() {
    const auto i =
        ui_.choose({say("Export"), {U"HTML", U"RTF (Word, WordPad, LibreOffice)", U"DOCX (Word)", U"PDF"}});
    if (i) {
        export_as(static_cast<Format>(*i));
    }
}

void Editor::cmd_export_html() {
    export_as(Format::html);
}
void Editor::cmd_export_rtf() {
    export_as(Format::rtf);
}
void Editor::cmd_export_docx() {
    export_as(Format::docx);
}
void Editor::cmd_export_pdf() {
    export_as(Format::pdf);
}

void Editor::export_as(Format format) {
    struct Kind {
        const char* extension;
        const char* title;
    };
    static constexpr Kind kKinds[] = {{".html", N_("Export to HTML")},
                                      {".rtf", N_("Export to RTF")},
                                      {".docx", N_("Export to DOCX")},
                                      {".pdf", N_("Export to PDF")}};
    const Kind& kind = kKinds[static_cast<size_t>(format)];
    const Text title = say(kind.title);
    if (!may_leave(title)) {
        return;
    }
    const path& own = doc().buffer.path;
    path name = own.empty() ? path("document") : own.stem();
    name += kind.extension;
    if (name == own.filename()) {  // not over the text itself
        name = own.stem();
        name += "-export";
        name += kind.extension;
    }
    const auto file = ask_new_file({title, folder_of_text(), paths::to_text(name), {}, own});
    if (!file) {
        message(say("Nothing was written"), true);
        return;
    }
    const Text text = text_to_export(doc());
    try {
        if (format == Format::pdf) {
            busy(say("Converting to PDF..."));
        }
        write_over(*file, format == Format::html   ? exporting::to_html(text, current().name())
                          : format == Format::rtf  ? exporting::to_rtf(text)
                          : format == Format::docx ? exporting::to_docx(text)
                                                   : exporting::to_pdf(text));
    } catch (const exporting::NoOffice&) {
        ui_.message(say("Export"),
                    say("PDF export needs LibreOffice (soffice).\n"
                        "Export to DOCX or HTML and print it to PDF from there."),
                    true);
        return;
    } catch (const exporting::Error&) {
        ui_.message(say("Export"), say("Conversion failed."), true);
        return;
    } catch (const std::system_error& error) {
        ui_.message(say("Error"), error_text(error), true);
        return;
    }
    message(say("Exported: %s", paths::to_text(*file)));
}

// ------------------------------------------------------------ printing
void Editor::cmd_print() {
    const std::vector<Text> printers = printing::printers();
    Text printer;
    if (printers.size() > 1) {
        const auto i = ui_.choose({say("Printer"), printers});
        if (!i) {
            return;
        }
        printer = printers[static_cast<size_t>(*i)];
    }
    const Text what = doc().has_selection() ? say("selection") : U"\"" + current().name() + U"\"";
    const auto copies = ask_number(say("Print"), say("Print %s. Copies:", what), 1, 1, 999);
    if (!copies) {
        return;
    }
    try {
        printing::print(text_to_export(doc()), printer, *copies);
    } catch (const printing::NoSystem&) {
        ui_.message(say("Print"), say("No print system found (lp/lpr). Export to PDF or DOCX instead."),
                    true);
        return;
    } catch (const printing::Error& error) {
        ui_.message(say("Print"), say("%s", error.what()), true);
        return;
    } catch (const std::system_error& error) {
        ui_.message(say("Print"), error_text(error), true);
        return;
    }
    message(say("Sent to printer"));
}

}  // namespace ded
