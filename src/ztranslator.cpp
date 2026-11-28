/**************************************************************************
* QKiSS - A modern implementation of KiSS (Kisekae) viewer in Qt 6.
*
* Copyright (C) 2024 - 2025 ono ono (kuanyui) <azazabc123@gmail.com>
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

#include "ztranslator.h"
#include <QHash>
#include <QDebug>
#include <QFile>
#include <QRegularExpression>
#include <QXmlStreamReader>

using namespace Qt::Literals::StringLiterals;

namespace {
/// The context in `src/zi18n/*.ts` for a text that is translated in every context
/// (ex: `&OK` comes from `KStandardGuiItem` on KDE, but from `QGnomeTheme` on GNOME).
constexpr QLatin1StringView ANY_CONTEXT = "*"_L1;
} // anonymous namespace

    /*
    // 悪役令嬢 v2
    { "&Copy", "コピーして差し上げますわ、オホホ！ (&C)" },
    { "Select All", "すべて選んでやりましてよ (&A)" },
    { "&Undo", "後悔なさいますの？ (&U)" },
    { "&Redo", "やり直してご覧なさいませ！ (&R)" },
    { "Cu&t", "切り取りざます！ (&T)" },
    { "&Paste", "貼り付けますのよ！ (&P)" },
    { "Delete", "消えなさいませ！オホホホ！" },
    { "Copy &Link Location", "リンクを写して差し上げますわ (&L)" },
    { "QScrollBar::Scroll here", "ここにスクロールなさいますの？" },
    { "QScrollBar::Top", "いっとう上へ参りますわ" },
    { "QScrollBar::Bottom", "奈落の底まで落ちていただきますの！" },
    { "QScrollBar::Page up", "前の頁へどうぞ" },
    { "QScrollBar::Page down", "次の頁へどうぞ" },
    { "QScrollBar::Scroll up", "上へ参りますわ" },
    { "QScrollBar::Scroll down", "下へ堕ちていただきますわ" },
    */


ZTranslator::ZTranslator(QObject *parent)
    : QTranslator(parent)
{
}

ZTranslator::ZTranslator(const QString &lang, QObject *parent)
    : QTranslator(parent)
{
    setLang(lang);
}

bool ZTranslator::setLang(const QString &lang)
{
    QFile file(u":/zi18n/ztranslator_%1.ts"_s.arg(lang));
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    QHash<QString, QString> translations;
    QString context;
    QString source;
    QXmlStreamReader xml(&file);
    while (!xml.atEnd()) {
        if (xml.readNext() != QXmlStreamReader::StartElement) { continue; }
        if (xml.name() == "name"_L1) {              // <context><name>
            context = xml.readElementText();
        } else if (xml.name() == "source"_L1) {     // <message><source>
            source = xml.readElementText();
        } else if (xml.name() == "translation"_L1) {    // <message><translation>
            const QXmlStreamAttributes attrs = xml.attributes();
            // `vanished` / `obsolete`: removed from `dummy_for_lupdate.cpp`. `lrelease` drops them too.
            const bool removed = attrs.value("type"_L1) == "vanished"_L1 || attrs.value("type"_L1) == "obsolete"_L1;
            const QString translation = xml.readElementText();
            if (removed || translation.isEmpty()) { continue; }    // Not translated: fallback to Qt itself
            translations.insert(context == ANY_CONTEXT ? source : u"%1::%2"_s.arg(context, source), translation);
        }
    }
    if (xml.hasError()) {
        qWarning().noquote() << "[ZTranslator] Cannot parse" << file.fileName() << ":" << xml.errorString();
        return false;
    }
    m_curLang = lang;
    m_translations = translations;
    initExtraTranslations();
    return true;
}


QString ZTranslator::translate(const char *context, const char *sourceText, const char *disambiguation, int n) const
{
    Q_UNUSED(sourceText);
    Q_UNUSED(disambiguation);
    Q_UNUSED(n);
    QString globalKey = sourceText;     // QString("::%1").arg(src);
    if (m_translations.contains(globalKey)) {
        return m_translations[globalKey];
    }
    QString ctxKey = QString("%1::%2").arg(context, sourceText);
    if (m_translations.contains(ctxKey)) {
        return m_translations[ctxKey];
    }

    if (m_extraTranslations.contains(globalKey)) {
        return m_extraTranslations[globalKey];
    }
    if (m_extraTranslations.contains(ctxKey)) {
        return m_extraTranslations[ctxKey];
    }
    // qkDebug.noquote() << R"#([ZTranslator] Not translated ( %1 )  %2::%3")#"_L1.arg(m_curLang, context, sourceText);
    return QString();   // fallback to Qt itself
}

void ZTranslator::initExtraTranslations()
{
    static QRegularExpression pattShortcut(R"( ?\(&[A-Za-z]\) ?)");
    QList<QString> keys = m_translations.keys();
    m_extraTranslations.clear();
    // qkDebug << "LANG <<" << m_curLang;
    // ===============================================================================
    // Remove `&` and add it as additional key for Windows, for example, `&OK` to `OK`.
    // ===============================================================================
    for (const QString &key : std::as_const(keys)) {
        if (!key.contains('&')) { continue; }
        QString newKey = key;
        newKey.remove('&');
        if (m_translations.contains(newKey)) { continue; }
        QString newValue = m_translations.value(key);
        newValue.remove(pattShortcut);
        // qkDebug << "TRANSLATE" << m_curLang << newKey << newValue;
        m_extraTranslations[newKey] = newValue;
    }
}
