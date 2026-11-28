#pragma once

/*

Coordinates written in a message, so they can be opened on the compass. The same formats CalandriApp
(mesh/Coords.kt) and Calandria Base (static/coords.js) recognize, so the whole family reads them alike:

  - Decimal with a point: "-31.459328, -64.305152" (also ";", "/" or only spaces in between).
  - Decimal with a comma, as written here: "-31,4593 -64,3051", "-31,4593; -64,3051", "-31,4593, -64,3051".
  - With a hemisphere: "31.4593 S 64.3051 O", "31°27'33.6"S 64°18'18.5"W" (O/W = west, E = east;
    seconds optional).
  - Links: geo:lat,lon, Google Maps (q=, ll=, @lat,lon, /place/lat,lon), OpenStreetMap (mlat=&mlon=,
    #map=z/lat/lon).

So hours, frequencies or heights are not taken for coordinates, decimals need 3 digits or more after the
separator and the values have to be in range (0,0 is not valid).

No std::regex (heavy on the ESP32, and no lookbehind): each of the eight regular expressions of Coords.kt
is matched by hand, in the same order and with the same results. Every one of them is deterministic once
written greedily (backtracking never finds another match), which is what makes this possible. Plain C++,
no Arduino: tools/coords_test.cpp runs the family's cases on a PC.

Offsets are bytes of the UTF-8 text (the app counts UTF-16 units; only the values have to agree).

*/

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

namespace CalandriaCoords
{

struct Hit {
    size_t start, end; // [start, end) in the text
    double lat, lon;
};

namespace detail
{

struct Text {
    const char *s;
    size_t n;
    char at(size_t i) const { return i < n ? s[i] : '\0'; }
    bool has(size_t i, const char *lit) const
    {
        const size_t l = strlen(lit);
        return i + l <= n && !memcmp(s + i, lit, l);
    }
};

inline bool isDigit(char c) { return c >= '0' && c <= '9'; }
inline bool isWord(char c) { return isDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
inline bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\x0B' || c == '\f' || c == '\r'; }
inline bool isSign(char c) { return c == '-' || c == '+'; }

inline size_t skipSpaces(const Text &t, size_t i)
{
    while (i < t.n && isSpace(t.s[i]))
        i++;
    return i;
}

// \d{min,max}, greedy: digits taken, or 0 if fewer than min
inline size_t digits(const Text &t, size_t i, size_t min, size_t max)
{
    size_t k = 0;
    while (k < max && isDigit(t.at(i + k)))
        k++;
    return k >= min ? k : 0;
}

// One of the alternatives (UTF-8) at i: its length, or 0
inline size_t oneOf(const Text &t, size_t i, std::initializer_list<const char *> alts)
{
    for (const char *a : alts)
        if (t.has(i, a))
            return strlen(a);
    return 0;
}

// A number as written ("-31,4593" -> -31.4593)
inline double value(const Text &t, size_t from, size_t to)
{
    std::string v(t.s + from, to - from);
    for (char &c : v)
        if (c == ',')
            c = '.';
    return strtod(v.c_str(), nullptr);
}

inline bool inRange(double lat, double lon) { return fabs(lat) <= 90 && fabs(lon) <= 180 && !(lat == 0 && lon == 0); }

// A match of one expression: where it ends, and its values (valid = in range)
struct Match {
    size_t end = 0;
    double lat = 0, lon = 0;
    bool valid = false;
};

inline bool done(Match &m, size_t end, double lat, double lon)
{
    m.end = end;
    m.lat = lat;
    m.lon = lon;
    m.valid = inRange(lat, lon);
    return true;
}

// [-+]?\d{min,max}\.\d+ (the link forms). Returns the end, or 0.
inline size_t linkNumber(const Text &t, size_t i, size_t maxInt)
{
    size_t j = i + (isSign(t.at(i)) ? 1 : 0);
    const size_t d = digits(t, j, 1, maxInt);
    if (!d || t.at(j + d) != '.')
        return 0;
    j += d + 1;
    const size_t f = digits(t, j, 1, SIZE_MAX);
    return f ? j + f : 0;
}

// \S* after a link
inline size_t restOfLink(const Text &t, size_t i)
{
    while (i < t.n && !isSpace(t.s[i]))
        i++;
    return i;
}

// https?:// ; returns the end, or 0
inline size_t scheme(const Text &t, size_t i)
{
    if (t.has(i, "https://"))
        return i + 8;
    if (t.has(i, "http://"))
        return i + 7;
    return 0;
}

// 1. geo:([-+]?\d{1,2}(?:\.\d+)?),([-+]?\d{1,3}(?:\.\d+)?)
inline bool geo(const Text &t, size_t i, Match &m)
{
    if (!t.has(i, "geo:"))
        return false;
    auto part = [&](size_t j, size_t maxInt) -> size_t {
        j += isSign(t.at(j)) ? 1 : 0;
        const size_t d = digits(t, j, 1, maxInt);
        if (!d)
            return 0;
        j += d;
        if (t.at(j) == '.' && isDigit(t.at(j + 1))) {
            j++;
            j += digits(t, j, 1, SIZE_MAX);
        }
        return j;
    };
    const size_t a = i + 4, aEnd = part(a, 2);
    if (!aEnd || t.at(aEnd) != ',')
        return false;
    const size_t b = aEnd + 1, bEnd = part(b, 3);
    if (!bEnd)
        return false;
    return done(m, bEnd, value(t, a, aEnd), value(t, b, bEnd));
}

// https?://\S*?<marker...>: marker(p, m) tries the rest of the expression with the marker at p
template <class Marker> inline bool link(const Text &t, size_t i, Match &m, Marker marker)
{
    const size_t from = scheme(t, i);
    if (!from)
        return false;
    for (size_t p = from; p <= t.n; p++) { // \S*? : the first p where the rest matches
        if (marker(p, m))
            return true;
        if (p >= t.n || isSpace(t.s[p]))
            break;
    }
    return false;
}

// LAT ,\s* LON — the Google form, after its marker
inline bool latCommaLon(const Text &t, size_t a, Match &m)
{
    const size_t aEnd = linkNumber(t, a, 2);
    if (!aEnd || t.at(aEnd) != ',')
        return false;
    const size_t b = skipSpaces(t, aEnd + 1), bEnd = linkNumber(t, b, 3);
    if (!bEnd)
        return false;
    return done(m, restOfLink(t, bEnd), value(t, a, aEnd), value(t, b, bEnd));
}

// 2. https?://\S*?(?:[?&](?:q|ll|query|daddr|destination)=|@|/place/)(LAT),\s*(LON)\S*
inline bool google(const Text &t, size_t i, Match &m)
{
    return link(
        t, i, m,
        [&](size_t p, Match &mm) {
            if (t.at(p) == '?' || t.at(p) == '&')
                for (const char *k : {"q=", "ll=", "query=", "daddr=", "destination="})
                    if (t.has(p + 1, k) && latCommaLon(t, p + 1 + strlen(k), mm))
                        return true;
            if (t.at(p) == '@' && latCommaLon(t, p + 1, mm))
                return true;
            return t.has(p, "/place/") && latCommaLon(t, p + 7, mm);
        });
}

// 3. https?://\S*?mlat=(LAT)&mlon=(LON)\S*
inline bool osmMarker(const Text &t, size_t i, Match &m)
{
    return link(
        t, i, m,
        [&](size_t p, Match &mm) {
            if (!t.has(p, "mlat="))
                return false;
            const size_t a = p + 5, aEnd = linkNumber(t, a, 2);
            if (!aEnd || !t.has(aEnd, "&mlon="))
                return false;
            const size_t b = aEnd + 6, bEnd = linkNumber(t, b, 3);
            return bEnd && done(mm, restOfLink(t, bEnd), value(t, a, aEnd), value(t, b, bEnd));
        });
}

// 4. https?://\S*?#map=\d{1,2}/(LAT)/(LON)\S*
inline bool osmMap(const Text &t, size_t i, Match &m)
{
    return link(
        t, i, m,
        [&](size_t p, Match &mm) {
            if (!t.has(p, "#map="))
                return false;
            const size_t z = digits(t, p + 5, 1, 2);
            if (!z || t.at(p + 5 + z) != '/')
                return false;
            const size_t a = p + 6 + z, aEnd = linkNumber(t, a, 2);
            if (!aEnd || t.at(aEnd) != '/')
                return false;
            const size_t b = aEnd + 1, bEnd = linkNumber(t, b, 3);
            return bEnd && done(mm, restOfLink(t, bEnd), value(t, a, aEnd), value(t, b, bEnd));
        });
}

inline bool hemiNS(char c) { return c == 'N' || c == 'S' || c == 'n' || c == 's'; }
inline bool hemiEW(char c) { return c == 'E' || c == 'O' || c == 'W' || c == 'e' || c == 'o' || c == 'w'; }
inline bool south(char c) { return c == 'S' || c == 's'; }
inline bool west(char c) { return c == 'O' || c == 'W' || c == 'o' || c == 'w'; }

// (\d{1,deg})\s*°\s*(\d{1,2})\s*['′’]\s*(?:(\d{1,2}(?:[.,]\d+)?)\s*(?:["″”]|''))?\s*  then the
// hemisphere letter. Returns where the letter is (0 = no match) and the value in degrees.
inline size_t dmsPart(const Text &t, size_t i, size_t maxDeg, double &deg)
{
    const size_t d = digits(t, i, 1, maxDeg);
    if (!d)
        return 0;
    size_t j = skipSpaces(t, i + d);
    if (!t.has(j, "\xC2\xB0")) // °
        return 0;
    j = skipSpaces(t, j + 2);
    const size_t mi = j, md = digits(t, j, 1, 2);
    if (!md)
        return 0;
    j = skipSpaces(t, j + md);
    const size_t q = oneOf(t, j, {"'", "\xE2\x80\xB2", "\xE2\x80\x99"}); // ' ′ ’
    if (!q)
        return 0;
    j = skipSpaces(t, j + q);
    double sec = 0;
    { // the seconds, optional
        const size_t sd = digits(t, j, 1, 2);
        if (sd) {
            size_t k = j + sd;
            if ((t.at(k) == '.' || t.at(k) == ',') && isDigit(t.at(k + 1))) {
                k++;
                k += digits(t, k, 1, SIZE_MAX);
            }
            const size_t sEnd = k;
            k = skipSpaces(t, k);
            const size_t qq = oneOf(t, k, {"\"", "\xE2\x80\xB3", "\xE2\x80\x9D", "''"}); // " ″ ” ''
            if (qq) {
                sec = value(t, j, sEnd);
                j = k + qq;
            }
        }
    }
    j = skipSpaces(t, j);
    deg = value(t, i, i + d) + value(t, mi, mi + md) / 60 + sec / 3600;
    return j;
}

// 5. Degrees, minutes and (optional) seconds with the hemisphere
inline bool dms(const Text &t, size_t i, Match &m)
{
    double lat, lon;
    const size_t h1 = dmsPart(t, i, 2, lat);
    if (!h1 || !hemiNS(t.at(h1)))
        return false;
    size_t j = h1 + 1;
    const size_t sepStart = j;
    while (j < t.n && (isSpace(t.s[j]) || t.s[j] == ',' || t.s[j] == ';'))
        j++;
    if (j == sepStart)
        return false;
    const size_t h2 = dmsPart(t, j, 3, lon);
    if (!h2 || !hemiEW(t.at(h2)))
        return false;
    return done(m, h2 + 1, south(t.at(h1)) ? -lat : lat, west(t.at(h2)) ? -lon : lon);
}

// \d{1,maxInt}[.,]\d{3,} — returns the end, or 0
inline size_t hemiNumber(const Text &t, size_t i, size_t maxInt)
{
    const size_t d = digits(t, i, 1, maxInt);
    if (!d || (t.at(i + d) != '.' && t.at(i + d) != ','))
        return 0;
    const size_t f = digits(t, i + d + 1, 3, SIZE_MAX);
    return f ? i + d + 1 + f : 0;
}

// \s*°?\s*
inline size_t optionalDegree(const Text &t, size_t i)
{
    i = skipSpaces(t, i);
    if (t.has(i, "\xC2\xB0"))
        i += 2;
    return skipSpaces(t, i);
}

// 6. (\d{1,2}[.,]\d{3,})\s*°?\s*([NSns])[\s,;]+(\d{1,3}[.,]\d{3,})\s*°?\s*([EOWeow])
inline bool hemiDecimal(const Text &t, size_t i, Match &m)
{
    const size_t aEnd = hemiNumber(t, i, 2);
    if (!aEnd)
        return false;
    const size_t h1 = optionalDegree(t, aEnd);
    if (!hemiNS(t.at(h1)))
        return false;
    size_t b = h1 + 1;
    while (b < t.n && (isSpace(t.s[b]) || t.s[b] == ',' || t.s[b] == ';'))
        b++;
    if (b == h1 + 1)
        return false;
    const size_t bEnd = hemiNumber(t, b, 3);
    if (!bEnd)
        return false;
    const size_t h2 = optionalDegree(t, bEnd);
    if (!hemiEW(t.at(h2)))
        return false;
    const double lat = value(t, i, aEnd), lon = value(t, b, bEnd);
    return done(m, h2 + 1, south(t.at(h1)) ? -lat : lat, west(t.at(h2)) ? -lon : lon);
}

// [-+]?\d{1,3}<dec>\d{3,}(?![\w<dec>]) when `last`, without the lookahead otherwise. End, or 0.
inline size_t plainNumber(const Text &t, size_t i, char dec, bool last)
{
    size_t j = i + (isSign(t.at(i)) ? 1 : 0);
    const size_t d = digits(t, j, 1, 3);
    if (!d || t.at(j + d) != dec)
        return 0;
    j += d + 1;
    const size_t f = digits(t, j, 3, SIZE_MAX);
    if (!f)
        return 0;
    j += f;
    if (last && (isWord(t.at(j)) || t.at(j) == dec))
        return 0;
    return j;
}

// (?<![\w.,]) at i
inline bool freeStart(const Text &t, size_t i)
{
    if (i == 0)
        return true;
    const char c = t.s[i - 1];
    return !isWord(c) && c != '.' && c != ',';
}

// 7. (?<![\w.,])([-+]?\d{1,3}\.\d{3,})\s*(?:[,;/]\s*|\s+)([-+]?\d{1,3}\.\d{3,})(?![\w.])
inline bool pointDecimal(const Text &t, size_t i, Match &m)
{
    if (!freeStart(t, i))
        return false;
    const size_t aEnd = plainNumber(t, i, '.', false);
    if (!aEnd)
        return false;
    const size_t q = skipSpaces(t, aEnd);
    size_t b;
    if (t.at(q) == ',' || t.at(q) == ';' || t.at(q) == '/')
        b = skipSpaces(t, q + 1);
    else if (q > aEnd)
        b = q;
    else
        return false;
    const size_t bEnd = plainNumber(t, b, '.', true);
    if (!bEnd)
        return false;
    return done(m, bEnd, value(t, i, aEnd), value(t, b, bEnd));
}

// 8. (?<![\w.,])([-+]?\d{1,3},\d{3,})(?:\s*[;/]\s*|,\s+|\s+)([-+]?\d{1,3},\d{3,})(?![\w,])
inline bool commaDecimal(const Text &t, size_t i, Match &m)
{
    if (!freeStart(t, i))
        return false;
    const size_t aEnd = plainNumber(t, i, ',', false);
    if (!aEnd)
        return false;
    auto second = [&](size_t b) {
        const size_t bEnd = plainNumber(t, b, ',', true);
        return bEnd && done(m, bEnd, value(t, i, aEnd), value(t, b, bEnd));
    };
    const size_t q = skipSpaces(t, aEnd);
    if ((t.at(q) == ';' || t.at(q) == '/') && second(skipSpaces(t, q + 1)))
        return true;
    if (t.at(aEnd) == ',' && isSpace(t.at(aEnd + 1)) && second(skipSpaces(t, aEnd + 1)))
        return true;
    return q > aEnd && second(q);
}

} // namespace detail

// Every coordinate pair in the text, not overlapping, in order (same rules as Coords.find)
inline std::vector<Hit> find(const char *text, size_t len)
{
    using namespace detail;
    const Text t{text, len};
    typedef bool (*Expr)(const Text &, size_t, Match &);
    static const Expr exprs[] = {geo, google, osmMarker, osmMap, dms, hemiDecimal, pointDecimal, commaDecimal};
    std::vector<Hit> hits;
    for (Expr e : exprs) {
        size_t pos = 0;
        while (pos < len) { // like Regex.findAll: the next match from pos, then go on after it
            Match m;
            size_t i = pos;
            while (i < len && !e(t, i, m))
                i++;
            if (i >= len)
                break;
            bool overlaps = false;
            for (const Hit &h : hits)
                overlaps |= i < h.end && h.start < m.end;
            if (!overlaps && m.valid) {
                Hit h{i, m.end, m.lat, m.lon};
                auto at = hits.begin();
                while (at != hits.end() && at->start < i)
                    ++at;
                hits.insert(at, h);
            }
            pos = m.end > i ? m.end : i + 1;
        }
    }
    return hits;
}

inline std::vector<Hit> find(const std::string &text) { return find(text.data(), text.size()); }

} // namespace CalandriaCoords
