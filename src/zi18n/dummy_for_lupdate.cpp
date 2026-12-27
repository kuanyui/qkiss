/**************************************************************************
* QKiSS - A modern implementation of KiSS (Kisekae) viewer in Qt 6.
*
* Copyright (C) 2026 ono ono (kuanyui) <azazabc123@gmail.com>
*
* This program is free software: you can redistribute it and/or modify
* it under the terms of the GNU General Public License as published by
* the Free Software Foundation, either version 3 of the License, or
* (at your option) any later version.
*
* This program is distributed in the hope that it will be useful,
* but WITHOUT ANY WARRANTY; without even the implied warranty of
* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
* GNU General Public License for more details.
*
* You should have received a copy of the GNU General Public License
* along with this program.  If not, see <http://www.gnu.org/licenses/>.
**************************************************************************/

// The source texts that `ZTranslator` translates, for `lupdate` only. This file is NOT compiled.
// After adding or removing a text here, run this in the repository root to update every `ztranslator_<lang>.ts`:
//
//     lupdate -locations none src/zi18n/dummy_for_lupdate.cpp -ts src/zi18n/ztranslator_*.ts
//
// - Context `*`: translated in every context (ex: `&OK` comes from `KStandardGuiItem` on KDE, but from `QGnomeTheme` on GNOME).
// - Other contexts: translated only in that context (ex: `QFileDialog`).
// - Write comments here, not in `*.ts`: `lupdate` removes XML comments from `*.ts`.
//
// Languages:
// - ja_KS: 関西弁
// - ja_OJ: お嬢さん
// - ja_AR: 悪役令嬢
// - ja_MK: メ〇〇キ
// - ja_ME: モニカ・エヴァレット
// - en_GB: British English

#include <QtGlobal>

[[maybe_unused]] static const char *const Z_SOURCE_TEXTS[] = {
    QT_TRANSLATE_NOOP("*", "&OK"),   // KStandardGuiItem::
    QT_TRANSLATE_NOOP("*", "&Cancel"),
    QT_TRANSLATE_NOOP("*", "&Apply"),
    QT_TRANSLATE_NOOP("*", "&Copy"),
    QT_TRANSLATE_NOOP("*", "Select All"),
    QT_TRANSLATE_NOOP("*", "&Undo"),
    QT_TRANSLATE_NOOP("*", "&Redo"),
    QT_TRANSLATE_NOOP("*", "Cu&t"),
    QT_TRANSLATE_NOOP("*", "&Paste"),
    QT_TRANSLATE_NOOP("*", "Delete"),
    QT_TRANSLATE_NOOP("*", "Copy &Link Location"),
    QT_TRANSLATE_NOOP("*", "&Word Wrap"),   // ZPlainTextEdit
    QT_TRANSLATE_NOOP("*", "&Close"),

    QT_TRANSLATE_NOOP("QFileDialog", "All Files (*)"),
    QT_TRANSLATE_NOOP("QFileDialog", "Look in:"),
    QT_TRANSLATE_NOOP("QFileDialog", "Back"),
    QT_TRANSLATE_NOOP("QFileDialog", "Go back"),
    QT_TRANSLATE_NOOP("QFileDialog", "Alt+Left"),
    QT_TRANSLATE_NOOP("QFileDialog", "Forward"),
    QT_TRANSLATE_NOOP("QFileDialog", "Go forward"),
    QT_TRANSLATE_NOOP("QFileDialog", "Alt+Right"),
    QT_TRANSLATE_NOOP("QFileDialog", "Parent Directory"),
    QT_TRANSLATE_NOOP("QFileDialog", "Go to the parent directory"),
    QT_TRANSLATE_NOOP("QFileDialog", "Alt+Up"),
    QT_TRANSLATE_NOOP("QFileDialog", "Create New Folder"),
    QT_TRANSLATE_NOOP("QFileDialog", "Create a New Folder"),
    QT_TRANSLATE_NOOP("QFileDialog", "List View"),
    QT_TRANSLATE_NOOP("QFileDialog", "Change to list view mode"),
    QT_TRANSLATE_NOOP("QFileDialog", "Detail View"),
    QT_TRANSLATE_NOOP("QFileDialog", "Change to detail view mode"),
    QT_TRANSLATE_NOOP("QFileDialog", "Sidebar"),
    QT_TRANSLATE_NOOP("QFileDialog", "List of places and bookmarks"),
    QT_TRANSLATE_NOOP("QFileDialog", "Files"),
    QT_TRANSLATE_NOOP("QFileDialog", "Files of type:"),
    QT_TRANSLATE_NOOP("QFileDialog", "File &name:"),
    QT_TRANSLATE_NOOP("QFileDialog", "&Open"),
    QT_TRANSLATE_NOOP("QFileDialog", "Show &hidden files"),
    QT_TRANSLATE_NOOP("QFileDialog", "&New Folder"),
    QT_TRANSLATE_NOOP("QFileDialog", "&Rename"),
    QT_TRANSLATE_NOOP("QFileDialog", "&Delete"),
    QT_TRANSLATE_NOOP("QFileDialog", "&Choose"),
    QT_TRANSLATE_NOOP("QFileDialog", "Remove"),
    QT_TRANSLATE_NOOP("QFileDialog", "Directory:"),

    QT_TRANSLATE_NOOP("QFileSystemModel", "Name"),
    QT_TRANSLATE_NOOP("QFileSystemModel", "Size"),
    QT_TRANSLATE_NOOP("QFileSystemModel", "Type"),
    QT_TRANSLATE_NOOP("QFileSystemModel", "Date Modified"),
    QT_TRANSLATE_NOOP("QFileSystemModel", "Computer"),

    QT_TRANSLATE_NOOP("KMessageWidget", "&Close"),
    QT_TRANSLATE_NOOP("KMessageWidget", "Close message"),
    QT_TRANSLATE_NOOP("KMessageWidget", "Note"),
    QT_TRANSLATE_NOOP("KMessageWidget", "Error"),

    QT_TRANSLATE_NOOP("KStandardActions", "&Up"),
    QT_TRANSLATE_NOOP("KStandardActions", "Go up"),
    QT_TRANSLATE_NOOP("KStandardActions", "&Refresh"),
    QT_TRANSLATE_NOOP("KStandardActions", "Refresh document"),
    QT_TRANSLATE_NOOP("KStandardActions", "&Rename…"),
    QT_TRANSLATE_NOOP("KStandardActions", "&Add Bookmark"),

    QT_TRANSLATE_NOOP("KBookmarkMenu", "New Bookmark Folder…"),
    QT_TRANSLATE_NOOP("KBookmarkMenu", "Create a new bookmark folder in this menu"),

    QT_TRANSLATE_NOOP("QIODevice", "No such file or directory"),

    QT_TRANSLATE_NOOP("QAbstractFileIconProvider", "Drive"),
    QT_TRANSLATE_NOOP("QAbstractFileIconProvider", "Folder"),
    QT_TRANSLATE_NOOP("QAbstractFileIconProvider", "Shortcut"),

    QT_TRANSLATE_NOOP("QScrollBar", "Scroll here"),
    QT_TRANSLATE_NOOP("QScrollBar", "Top"),
    QT_TRANSLATE_NOOP("QScrollBar", "Bottom"),
    QT_TRANSLATE_NOOP("QScrollBar", "Page up"),
    QT_TRANSLATE_NOOP("QScrollBar", "Page down"),
    QT_TRANSLATE_NOOP("QScrollBar", "Scroll up"),
    QT_TRANSLATE_NOOP("QScrollBar", "Scroll down"),

    QT_TRANSLATE_NOOP("QCommandLineParser", "Usage: %1"),   // qkiss --help
    QT_TRANSLATE_NOOP("QCommandLineParser", "[options]"),
    QT_TRANSLATE_NOOP("QCommandLineParser", "Options:"),
    QT_TRANSLATE_NOOP("QCommandLineParser", "Arguments:"),
    QT_TRANSLATE_NOOP("QCommandLineParser", "Displays help on commandline options."),
    QT_TRANSLATE_NOOP("QCommandLineParser", "Displays help, including generic Qt options."),
    QT_TRANSLATE_NOOP("QCommandLineParser", "Displays version information."),
    QT_TRANSLATE_NOOP("QCommandLineParser", "Unknown option '%1'."),
    QT_TRANSLATE_NOOP("QCommandLineParser", "Unknown options: %1."),

    QT_TRANSLATE_NOOP("ZDesktopServices", "Cannot Open"),
    QT_TRANSLATE_NOOP("ZDesktopServices", "Cannot open \"%1\": %2."),
    QT_TRANSLATE_NOOP("ZDesktopServices", R"#(Cannot open "%1": this system has no XDG Desktop Portal that can open it.
Install `xdg-desktop-portal` and a backend that can choose apps,
such as `xdg-desktop-portal-gtk` or `xdg-desktop-portal-kde`.)#"),
    QT_TRANSLATE_NOOP("ZDesktopServices", R"#(Cannot open "%1": the XDG Desktop Portal failed.)#"),
};
