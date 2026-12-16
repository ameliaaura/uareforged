#ifndef TEXT_WRAP_H_INCLUDED
#define TEXT_WRAP_H_INCLUDED

// Two-line message boxes (the confirm box): a text written as two lines in the .lng files
// can be wider than the box in a wider font (the 1998 look's bitmap font). WrapTwoLines
// keeps the two lines when both fit, else joins them and splits again where both fit,
// preferring the end of a sentence. WrapLines splits one message over several rows (the panels' message
// boxes); FitParagraph does the same for a few fixed lines (the Input page's intro). Header only
// (tests/options_layout_test.cpp).

#include <string>
#include <utility>
#include <vector>

namespace TextWrap
{

inline std::string Trim(const std::string &s)
{
    const size_t b = s.find_first_not_of(" \t");
    if ( b == std::string::npos )
        return std::string();
    const size_t e = s.find_last_not_of(" \t");
    return s.substr(b, e - b + 1);
}

// measure(text) = its width in pixels; room = the width a line may take.
// Returns the two lines to show (the second may be empty).
template <typename Measure>
std::pair<std::string, std::string> WrapTwoLines(const std::string &a, const std::string &b, Measure measure, int room)
{
    const std::string ta = Trim(a), tb = Trim(b);
    if ( room <= 0 || (measure(ta) <= room && measure(tb) <= room) )
        return std::make_pair(a, b);

    std::string all = ta;
    if ( !tb.empty() )
        all += (all.empty() ? "" : " ") + tb;

    // every place between two words
    std::vector<size_t> cuts;
    for (size_t i = 0; i < all.size(); i++)
        if ( all[i] == ' ' && i > 0 && all[i - 1] != ' ' )
            cuts.push_back(i);

    int bestScore = -1;
    size_t best = std::string::npos;
    int bestOver = -1;
    size_t bestOverCut = std::string::npos;
    for (size_t c : cuts)
    {
        const std::string l1 = Trim(all.substr(0, c)), l2 = Trim(all.substr(c + 1));
        const int w1 = measure(l1), w2 = measure(l2);
        const int widest = w1 > w2 ? w1 : w2;
        if ( widest <= room )
        {
            // both fit: a sentence end wins, then the most even pair
            const bool sentence = !l1.empty() && (l1.back() == '.' || l1.back() == '!' || l1.back() == '?' ||
                                                  l1.back() == ':' || l1.back() == ';');
            const int score = (sentence ? 1000000 : 0) + (room - widest);
            if ( score > bestScore )
            {
                bestScore = score;
                best = c;
            }
        }
        else if ( bestOver < 0 || widest < bestOver )
        {
            bestOver = widest;
            bestOverCut = c;
        }
    }
    if ( best == std::string::npos )
        best = bestOverCut;   // nothing fits in two lines: the most even split (the least cut off)
    if ( best == std::string::npos )
        return std::make_pair(all, std::string());
    return std::make_pair(Trim(all.substr(0, best)), Trim(all.substr(best + 1)));
}

// A message the .lng writes as fixed lines, made one paragraph for WrapLines. A line break becomes a space,
// except after a word broken with a hyphen for the 1998 layout ("Fahr- \zeugsteuerung", German tips): before a
// small letter the hyphen goes and the word is joined ("Fahrzeugsteuerung"); before a capital or a digit the hyphen
// stays and the parts are joined ("Schwadronen-Manager"); before "und", "oder" and their like it is a word's
// shared ending and stays with a space ("Vor- und Nachteile"). A dash between words (" - ") is kept as it is.
inline bool SmallLetterAt(const std::string &t, size_t i)
{
    const unsigned char c = i < t.size() ? (unsigned char)t[i] : 0, d = i + 1 < t.size() ? (unsigned char)t[i + 1] : 0;
    if ( c >= 'a' && c <= 'z' )
        return true;
    if ( c == 0xC3 )   // Latin-1 small letters: U+00DF..U+00FF except U+00F7
        return d >= 0x9F && d <= 0xBF && d != 0xB7;
    if ( c == 0xD0 )   // Cyrillic small letters U+0430..U+043F
        return d >= 0xB0 && d <= 0xBF;
    if ( c == 0xD1 )   // U+0440..U+045F
        return d >= 0x80 && d <= 0x9F;
    return false;
}

inline std::string JoinLines(const std::string &text)
{
    static const char *const shared[] = {"und", "oder", "bzw.", "bis", "sowie", "and", "or", "et", "ou",
                                         "\xD0\xB8", "\xD0\xB8\xD0\xBB\xD0\xB8"};   // (Russian "and", "or")
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); i++)
    {
        const char c = text[i];
        if ( c != '\n' && c != '\r' )
        {
            out += c;
            continue;
        }
        size_t next = i + 1;
        while ( next < text.size() && (text[next] == ' ' || text[next] == '\n' || text[next] == '\r') )
            next++;
        size_t end = out.size();
        while ( end > 0 && out[end - 1] == ' ' )
            end--;
        const bool hyphen = end >= 2 && out[end - 1] == '-' && out[end - 2] != ' ' && out[end - 2] != '-' && next < text.size();
        if ( !hyphen )
        {
            out += ' ';
            continue;
        }
        size_t wordEnd = next;
        while ( wordEnd < text.size() && text[wordEnd] != ' ' && text[wordEnd] != '\n' && text[wordEnd] != '\r' )
            wordEnd++;
        const std::string word = text.substr(next, wordEnd - next);
        bool conj = false;
        for (const char *w : shared)
            conj = conj || word == w;
        out.resize(end);
        if ( conj )
            out += ' ';
        else if ( SmallLetterAt(text, next) )
            out.resize(end - 1);
        i = next - 1;
    }
    return out;
}

// One message in as many lines as it needs (at most maxLines), split between words where each fits in
// `room`; a single word wider than the room keeps a line of its own. A text that fits is returned as it is.
template <typename Measure>
std::vector<std::string> WrapLines(const std::string &text, Measure measure, int room, int maxLines)
{
    std::vector<std::string> out;
    if ( room <= 0 || maxLines <= 1 || measure(text) <= room )
    {
        out.push_back(text);
        return out;
    }
    std::string cur;
    size_t at = 0;
    const std::string t = Trim(text);
    while ( at < t.size() )
    {
        size_t sp = t.find(' ', at);
        const std::string word = t.substr(at, sp == std::string::npos ? std::string::npos : sp - at);
        at = (sp == std::string::npos) ? t.size() : sp + 1;
        if ( word.empty() )
            continue;
        const std::string tryLine = cur.empty() ? word : cur + " " + word;
        if ( cur.empty() || measure(tryLine) <= room || (int)out.size() + 1 >= maxLines )
            cur = tryLine;   // the last allowed line takes the rest (cut off as before)
        else
        {
            out.push_back(cur);
            cur = word;
        }
    }
    if ( !cur.empty() || out.empty() )
        out.push_back(cur);
    return out;
}

// A paragraph the .lng writes as a few fixed lines (the Input page's intro): the lines as they are when each fits
// in `room`, else the same words wrapped again over the same number of lines (the last one takes what is left) when
// that cuts off less than the lines as they are (the pixels past `room`, all lines together); on a tie the lines as
// they are. Always as many lines as given; a line left over is empty.
template <typename Measure>
std::vector<std::string> FitParagraph(const std::vector<std::string> &lines, Measure measure, int room)
{
    bool fits = true;
    for (const std::string &l : lines)
        if ( measure(Trim(l)) > room )
            fits = false;
    if ( room <= 0 || fits || lines.size() < 2 )
        return lines;
    std::string all;
    for (const std::string &l : lines)
    {
        const std::string t = Trim(l);
        if ( !t.empty() )
            all += (all.empty() ? "" : " ") + t;
    }
    std::vector<std::string> out = WrapLines(all, measure, room, (int)lines.size());
    auto over = [&](const std::vector<std::string> &ls) {
        long long n = 0;
        for (const std::string &l : ls)
        {
            const int w = measure(Trim(l));
            n += w > room ? w - room : 0;
        }
        return n;
    };
    if ( over(out) >= over(lines) )
        return lines;
    out.resize(lines.size());
    return out;
}

}

#endif
