/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "markdown.h"

#include <QFont>
#include <QFontMetricsF>
#include <QList>
#include <QPainter>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QTextLayout>
#include <QTextOption>

#include <algorithm>
#include <cmath>

namespace
{
using Formats = QList<QTextLayout::FormatRange>;

struct Fence {
    QChar sign;
    qsizetype length = 0; ///< 0: not in a code block
    QString language;

    /** Takes the next line. True if it is a ``` line. */
    bool take(const QString &line)
    {
        static const QRegularExpression open(QStringLiteral("^ {0,3}(`{3,}|~{3,})\\s*([^`\\s]*)[^`]*$"));
        const QRegularExpressionMatch match = open.match(line);
        if (!match.hasMatch()) {
            return false;
        }
        const QString signs = match.captured(1);
        if (length == 0) {
            sign = signs.front();
            length = signs.size();
            language = match.captured(2).toLower();
            return true;
        }
        if (signs.front() != sign || signs.size() < length || line.trimmed() != signs) {
            return false; // code that looks like one
        }
        length = 0;
        return true;
    }
};

QFont fontOf(int pixels, bool bold)
{
    QFont font; // as CanvasDocument::layoutFont()
    font.setBold(bold);
    font.setPixelSize(std::max(1, pixels));
    font.setHintingPreference(QFont::PreferNoHinting);
    return font;
}

QFont codeFont(int pixels)
{
    QFont font = fontOf(pixels, false);
    font.setFamilies({QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas"), QStringLiteral("DejaVu Sans Mono"), QStringLiteral("Liberation Mono"), QStringLiteral("Courier New")});
    font.setStyleHint(QFont::Monospace);
    font.setFixedPitch(true);
    return font;
}

struct Colors {
    QColor box;
    QColor comment;
    QColor string;
    QColor number;
    QColor keyword;
    QColor link;

    explicit Colors(const QColor &paper)
    {
        const bool dark = paper.lightnessF() < 0.5F;
        const auto mix = [&paper](int to, double share) { return QColor(qRound(paper.red() + (to - paper.red()) * share), qRound(paper.green() + (to - paper.green()) * share), qRound(paper.blue() + (to - paper.blue()) * share)); };
        box = dark ? mix(255, 0.11) : mix(0, 0.06); // opaque: the lines of the paper would disturb
        comment = QColor(dark ? 0x9aa7b4 : 0x5b6672);
        string = QColor(dark ? 0x8ddb8c : 0x116329);
        number = QColor(dark ? 0x79c0ff : 0x0550ae);
        keyword = QColor(dark ? 0xff8f85 : 0xb3202b);
        link = QColor(dark ? 0x79c0ff : 0x0550ae);
    }
};

struct Style {
    bool bold = false;
    bool italic = false;
    bool strike = false;
};

/** Turns the marks inside one line into formats. */
class Inline
{
public:
    Inline(int pixels, const Colors &colors)
        : m_pixels(pixels)
        , m_colors(colors)
    {
    }

    void add(const QString &source, Style style)
    {
        QString plain;
        const auto flush = [&]() {
            append(plain, style, false, false);
            plain.clear();
        };
        for (qsizetype i = 0; i < source.size();) {
            const QChar c = source.at(i);
            if (c == QLatin1Char('\\') && i + 1 < source.size() && QStringLiteral("\\`*_~[]!#-+.()").contains(source.at(i + 1))) {
                plain += source.at(i + 1);
                i += 2;
                continue;
            }
            const qsizetype run = runAt(source, i);
            if (c == QLatin1Char('`')) {
                const qsizetype end = endOfCode(source, i + run, run);
                if (end > 0) {
                    flush();
                    QString code = source.mid(i + run, end - i - run);
                    if (code.size() > 2 && code.startsWith(QLatin1Char(' ')) && code.endsWith(QLatin1Char(' '))) {
                        code = code.mid(1, code.size() - 2);
                    }
                    append(code, style, true, false);
                    i = end + run;
                    continue;
                }
                plain += source.mid(i, run);
                i += run;
                continue;
            }
            if (c == QLatin1Char('[') || (c == QLatin1Char('!') && i + 1 < source.size() && source.at(i + 1) == QLatin1Char('['))) {
                static const QRegularExpression link(QStringLiteral("\\G!?\\[([^\\[\\]]+)\\]\\(([^()\\s]*(?:\\([^()\\s]*\\)[^()\\s]*)*)(?:\\s+\"[^\"]*\")?\\)"));
                const QRegularExpressionMatch match = link.match(source, i);
                if (match.hasMatch()) {
                    flush();
                    append(match.captured(1), style, false, c == QLatin1Char('['));
                    i = match.capturedEnd();
                    continue;
                }
            }
            if (c == QLatin1Char('*') || c == QLatin1Char('_') || (c == QLatin1Char('~') && run == 2)) {
                const qsizetype marks = std::min<qsizetype>(run, 3);
                const qsizetype end = run <= 3 ? endOfEmphasis(source, i, marks) : -1;
                if (end > 0) {
                    flush();
                    Style inner = style;
                    if (c == QLatin1Char('~')) {
                        inner.strike = true;
                    } else {
                        inner.bold = inner.bold || marks >= 2;
                        inner.italic = inner.italic || marks != 2;
                    }
                    add(source.mid(i + marks, end - i - marks), inner);
                    i = end + marks;
                    continue;
                }
                plain += source.mid(i, run);
                i += run;
                continue;
            }
            plain += c;
            ++i;
        }
        flush();
    }

    QString text;
    Formats formats;

private:
    static qsizetype runAt(const QString &source, qsizetype at)
    {
        qsizetype end = at;
        while (end < source.size() && source.at(end) == source.at(at)) {
            ++end;
        }
        return end - at;
    }

    static qsizetype endOfCode(const QString &source, qsizetype from, qsizetype run)
    {
        for (qsizetype i = from; i < source.size(); i += source.at(i) == QLatin1Char('`') ? runAt(source, i) : 1) {
            if (source.at(i) == QLatin1Char('`') && runAt(source, i) == run) {
                return i;
            }
        }
        return -1;
    }

    /** Only where a word begins and ends: 2*3*4 and snake_case_names stay as they are. */
    static qsizetype endOfEmphasis(const QString &source, qsizetype at, qsizetype marks)
    {
        const QChar sign = source.at(at);
        const qsizetype from = at + marks;
        if ((at > 0 && source.at(at - 1).isLetterOrNumber()) || from >= source.size() || source.at(from).isSpace()) {
            return -1;
        }
        QList<qsizetype> inside; // lengths of the marks opened since
        for (qsizetype i = from; i < source.size();) {
            const QChar c = source.at(i);
            if (c == QLatin1Char('\\')) {
                i += 2;
                continue;
            }
            const qsizetype run = runAt(source, i);
            if (c == QLatin1Char('`')) {
                const qsizetype end = endOfCode(source, i + run, run);
                i = end > 0 ? end + run : i + run;
                continue;
            }
            if (c == sign) {
                const bool closes = i > from && !source.at(i - 1).isSpace() && (i + run >= source.size() || !source.at(i + run).isLetterOrNumber());
                const bool opens = i + run < source.size() && !source.at(i + run).isSpace() && !source.at(i - 1).isLetterOrNumber();
                if (closes && !inside.isEmpty() && run == inside.last()) {
                    inside.removeLast();
                } else if (closes && !inside.isEmpty() && run == inside.last() + marks) {
                    return i + inside.last(); // the first ones close what is inside
                } else if (closes && run == marks) {
                    return i;
                } else if (opens) {
                    inside.append(run);
                }
                i += run;
                continue;
            }
            ++i;
        }
        return -1;
    }

    void append(const QString &part, Style style, bool code, bool link)
    {
        if (part.isEmpty()) {
            return;
        }
        if (style.bold || style.italic || style.strike || code || link) {
            QTextLayout::FormatRange range;
            range.start = int(text.size());
            range.length = int(part.size());
            if (code) {
                range.format.setFont(codeFont(qRound(m_pixels * 0.9)));
                range.format.setBackground(m_colors.box);
            }
            if (style.bold) {
                range.format.setFontWeight(QFont::Bold);
            }
            if (style.italic) {
                range.format.setFontItalic(true);
            }
            if (style.strike) {
                range.format.setFontStrikeOut(true);
            }
            if (link) {
                range.format.setForeground(m_colors.link);
                range.format.setFontUnderline(true);
            }
            formats.append(range);
        }
        text += part;
    }

    int m_pixels;
    const Colors &m_colors;
};

/** Colours for R, Python and, roughly, everything that looks like them. @p quote: an open string of several lines. */
Formats highlight(const QString &line, const QString &language, const Colors &colors, QString *quote)
{
    static const QSet<QString> none {QStringLiteral("text"), QStringLiteral("txt"), QStringLiteral("plain"), QStringLiteral("output")};
    if (none.contains(language)) {
        return {};
    }
    static const QSet<QString> r {
        QStringLiteral("if"),    QStringLiteral("else"),     QStringLiteral("for"),  QStringLiteral("while"), QStringLiteral("repeat"), QStringLiteral("in"),  QStringLiteral("next"),    QStringLiteral("break"),
        QStringLiteral("return"), QStringLiteral("function"), QStringLiteral("TRUE"), QStringLiteral("FALSE"), QStringLiteral("NULL"),   QStringLiteral("NA"),  QStringLiteral("NaN"),     QStringLiteral("Inf"),
        QStringLiteral("library"), QStringLiteral("require")};
    static const QSet<QString> python {
        QStringLiteral("if"),     QStringLiteral("else"),   QStringLiteral("elif"),  QStringLiteral("for"),   QStringLiteral("while"), QStringLiteral("in"),    QStringLiteral("not"),      QStringLiteral("and"),   QStringLiteral("or"),
        QStringLiteral("is"),     QStringLiteral("def"),    QStringLiteral("class"), QStringLiteral("return"), QStringLiteral("yield"), QStringLiteral("import"), QStringLiteral("from"),    QStringLiteral("as"),    QStringLiteral("with"),
        QStringLiteral("try"),    QStringLiteral("except"), QStringLiteral("finally"), QStringLiteral("raise"), QStringLiteral("pass"), QStringLiteral("break"), QStringLiteral("continue"), QStringLiteral("lambda"), QStringLiteral("None"),
        QStringLiteral("True"),   QStringLiteral("False"),  QStringLiteral("async"), QStringLiteral("await"), QStringLiteral("global")};
    const bool isPython = language == QLatin1String("python") || language == QLatin1String("py");
    const bool isR = language == QLatin1String("r") || language == QLatin1String("{r}") || language == QLatin1String("{r");
    static const QSet<QString> slashes {QStringLiteral("c"), QStringLiteral("cpp"), QStringLiteral("c++"), QStringLiteral("java"), QStringLiteral("js"), QStringLiteral("javascript"), QStringLiteral("ts"), QStringLiteral("rust"), QStringLiteral("go"), QStringLiteral("cs")};
    const bool slash = slashes.contains(language);
    const QString comment = slash ? QStringLiteral("//") : language == QLatin1String("sql") ? QStringLiteral("--") : QStringLiteral("#");

    Formats formats;
    const auto color = [&formats](qsizetype from, qsizetype to, const QColor &with, bool italic = false) {
        QTextLayout::FormatRange range;
        range.start = int(from);
        range.length = int(to - from);
        range.format.setForeground(with);
        range.format.setFontItalic(italic);
        formats.append(range);
    };
    static const QRegularExpression number(QStringLiteral("\\G(?:0[xX][0-9a-fA-F]+|(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][+-]?\\d+)?)[Lij]?"));
    static const QRegularExpression word(QStringLiteral("\\G[\\p{L}_.][\\p{L}\\p{N}_.]*"), QRegularExpression::UseUnicodePropertiesOption);
    const auto endOfString = [&line, quote](qsizetype from) {
        for (qsizetype i = from; i < line.size(); ++i) {
            if (line.at(i) == QLatin1Char('\\')) {
                ++i;
            } else if (line.mid(i, quote->size()) == *quote) {
                i += quote->size();
                quote->clear();
                return i;
            }
        }
        return line.size();
    };
    qsizetype i = 0;
    if (!quote->isEmpty()) {
        i = endOfString(0);
        color(0, i, colors.string);
    }
    while (i < line.size()) {
        const QChar c = line.at(i);
        if (line.mid(i, comment.size()) == comment) {
            color(i, line.size(), colors.comment, true);
            break;
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            const QString three(3, c);
            *quote = isPython && line.mid(i, 3) == three ? three : QString(c);
            const qsizetype end = endOfString(i + quote->size());
            color(i, end, colors.string);
            if (quote->size() == 1 && !isR) {
                quote->clear(); // only in R such a string goes on in the next line
            }
            i = end;
            continue;
        }
        if (const QRegularExpressionMatch match = word.match(line, i); match.hasMatch() && !(c == QLatin1Char('.') && i + 1 < line.size() && line.at(i + 1).isDigit())) {
            const QString name = match.captured();
            if ((!isPython && r.contains(name)) || (!isR && python.contains(name))) {
                color(i, match.capturedEnd(), colors.keyword);
            }
            i = match.capturedEnd();
            continue;
        }
        if (const QRegularExpressionMatch match = number.match(line, i); match.hasMatch()) {
            color(i, match.capturedEnd(), colors.number);
            i = match.capturedEnd();
            continue;
        }
        ++i;
    }
    return formats;
}

/** One line of the source, wrapped. The first line begins at @p left, the others at @p hanging. Returns the height. */
double drawLine(const QString &text, const QFont &font, const Formats &formats, double left, double hanging, double right, double top, QPainter *painter)
{
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    QTextLayout layout(text, font);
    layout.setTextOption(option);
    layout.setFormats(formats);
    double height = 0;
    double x = left;
    layout.beginLayout();
    for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
        line.setLineWidth(std::max(1.0, right - x));
        line.setPosition(QPointF(x, height));
        height += line.height();
        x = hanging;
    }
    layout.endLayout();
    if (painter) {
        layout.draw(painter, QPointF(0, top));
    }
    return height;
}

/** Tabs would be of no use at the size of the layout. */
QString withSpaces(const QString &line)
{
    QString text;
    for (const QChar c : line) {
        if (c == QLatin1Char('\t')) {
            text += QString(4 - text.size() % 4, QLatin1Char(' '));
        } else {
            text += c;
        }
    }
    return text;
}

qsizetype leadingSpaces(const QString &line)
{
    qsizetype count = 0;
    while (count < line.size() && line.at(count) == QLatin1Char(' ')) {
        ++count;
    }
    return count;
}

double codeBlock(const QStringList &lines, const QString &language, int pixels, double width, double top, QPainter *painter, const Colors &colors)
{
    const QFont font = codeFont(qRound(pixels * 0.9));
    const double letter = QFontMetricsF(font).horizontalAdvance(QLatin1Char('0'));
    const double paddingX = std::min(pixels * 0.5, width / 8);
    const double paddingY = pixels * 0.35;
    const double right = width - paddingX;
    const auto run = [&](QPainter *target) {
        double y = top + paddingY;
        QString quote;
        for (const QString &source : lines) {
            const QString line = withSpaces(source);
            // what does not fit goes on a little further in than its line begins
            const double hanging = paddingX + std::min(double(leadingSpaces(line) + 2) * letter, (right - paddingX) / 2);
            y += drawLine(line, font, highlight(line, language, colors, &quote), paddingX, hanging, right, y, target);
        }
        return y + paddingY - top;
    };
    const double height = run(nullptr);
    if (painter) {
        painter->save();
        painter->setPen(Qt::NoPen);
        painter->setBrush(colors.box);
        painter->drawRoundedRect(QRectF(0, top, width, height), pixels * 0.25, pixels * 0.25);
        painter->restore();
        run(painter);
    }
    return height;
}
}

bool Markdown::hasCodeBlock(const QString &text)
{
    if (!text.contains(QLatin1String("```")) && !text.contains(QLatin1String("~~~"))) {
        return false;
    }
    const QStringList lines = text.split(QLatin1Char('\n'));
    return std::any_of(lines.begin(), lines.end(), [](const QString &line) { return Fence().take(line); });
}

bool Markdown::isInCodeBlock(const QString &text, int line)
{
    Fence fence;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (int i = 0; i < lines.size() && i <= line; ++i) {
        const bool isFence = fence.take(lines.at(i));
        if (i == line) {
            return isFence || fence.length > 0;
        }
    }
    return false;
}

QString Markdown::toggledCodeBlock(const QString &text)
{
    QStringList lines = text.split(QLatin1Char('\n'));
    Fence fence;
    if (lines.size() >= 2 && fence.take(lines.constFirst())) {
        qsizetype i = 1;
        while (i < lines.size() && !fence.take(lines.at(i))) {
            ++i;
        }
        if (i == lines.size() - 1) {
            return lines.mid(1, lines.size() - 2).join(QLatin1Char('\n'));
        }
    }
    // longer than any in the text, which may be about Markdown
    QString marks = QStringLiteral("```");
    while (text.contains(marks)) {
        marks += QLatin1Char('`');
    }
    return marks + QLatin1Char('\n') + text + QLatin1Char('\n') + marks;
}

double Markdown::layout(const QString &text, int pixels, double width, bool bold, bool rich, QPainter *painter, const QColor &paper)
{
    static const QRegularExpression heading(QStringLiteral("^ {0,3}(#{1,6})\\s+(.*?)(?:\\s+#+)?\\s*$"));
    static const QRegularExpression rule(QStringLiteral("^ {0,3}([-*_])(?:\\s*\\1){2,}\\s*$"));
    static const QRegularExpression item(QStringLiteral("^(\\s*)([-*+\u2022]|\\d{1,9}[.)])\\s+(.*)$"));
    static constexpr double HeadingSizes[] = {1.6, 1.4, 1.2, 1.1, 1.0, 1.0};
    const QString bullet = QStringLiteral("\u2022 ");
    const Colors colors(paper);
    const QFont font = fontOf(pixels, bold);
    const QFontMetricsF metrics(font);

    double y = 0;
    const QStringList lines = text.split(QLatin1Char('\n'));
    Fence fence;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QString &line = lines.at(i);
        if (fence.take(line)) {
            const QString language = fence.language;
            QStringList code;
            for (++i; i < lines.size() && !fence.take(lines.at(i)); ++i) {
                code.append(lines.at(i));
            }
            if (code.isEmpty()) {
                code.append(QString());
            }
            y += codeBlock(code, language, pixels, width, y, painter, colors);
            continue;
        }
        if (!rich) {
            y += drawLine(line, font, {}, 0, line.startsWith(bullet) ? metrics.horizontalAdvance(bullet) : 0, width, y, painter);
            continue;
        }
        if (const QRegularExpressionMatch match = heading.match(line); match.hasMatch()) {
            const int size = qRound(pixels * HeadingSizes[match.capturedLength(1) - 1]);
            Inline content(size, colors);
            content.add(match.captured(2), {});
            y += drawLine(content.text, fontOf(size, true), content.formats, 0, 0, width, y, painter);
            continue;
        }
        if (rule.match(line).hasMatch()) {
            if (painter) {
                painter->save();
                QPen pen(painter->pen().color());
                pen.setWidthF(pixels * 0.05);
                painter->setPen(pen);
                painter->drawLine(QPointF(0, y + metrics.height() / 2), QPointF(width, y + metrics.height() / 2));
                painter->restore();
            }
            y += metrics.height();
            continue;
        }
        Inline content(pixels, colors);
        if (const QRegularExpressionMatch match = item.match(line); match.hasMatch()) {
            const QString sign = match.captured(2);
            const QString marker = sign.front().isDigit() ? sign + QLatin1Char(' ') : bullet;
            const double left = std::min(double(withSpaces(match.captured(1)).size()) * pixels * 0.5, width / 2);
            content.add(match.captured(3), {});
            for (QTextLayout::FormatRange &range : content.formats) {
                range.start += int(marker.size());
            }
            y += drawLine(marker + content.text, font, content.formats, left, left + metrics.horizontalAdvance(marker), width, y, painter);
            continue;
        }
        content.add(line, {});
        y += drawLine(content.text, font, content.formats, 0, 0, width, y, painter);
    }
    return y;
}
