// The cases of CalandriApp's CoordsTest.kt (the same ones Calandria Base passes), run against
// CalandriaCoords.h on a PC. Any C++17 compiler; from this folder:
//   g++ -std=c++17 -I.. coords_test.cpp -o coords_test && ./coords_test
//   (or: zig c++ -std=c++17 -I.. coords_test.cpp -o coords_test.exe)
// Exit code 0 = all pass.

#include "CalandriaCoords.h"

#include <cmath>
#include <cstdio>
#include <string>

static int failures = 0, checks = 0;

static void fail(const std::string &text, const char *why)
{
    failures++;
    printf("FALLA  %-60s %s\n", text.c_str(), why);
}

// Exactly one pair, near (lat, lon)
static void one(const std::string &text, double lat, double lon)
{
    checks++;
    const auto h = CalandriaCoords::find(text);
    if (h.size() != 1) {
        char b[48];
        snprintf(b, sizeof(b), "%u pares en vez de 1", (unsigned)h.size());
        return fail(text, b);
    }
    if (fabs(h[0].lat - lat) > 1e-4 || fabs(h[0].lon - lon) > 1e-4) {
        char b[96];
        snprintf(b, sizeof(b), "dio %.6f, %.6f; esperaba %.6f, %.6f", h[0].lat, h[0].lon, lat, lon);
        return fail(text, b);
    }
    printf("ok     %s\n", text.c_str());
}

static void none(const std::string &text)
{
    checks++;
    if (!CalandriaCoords::find(text).empty())
        return fail(text, "no debería ver coordenadas");
    printf("ok     (nada) %s\n", text.c_str());
}

int main()
{
    // CoordsTest.kt
    one("-31.459328, -64.305152", -31.459328, -64.305152);
    one("estoy en -31.4593 -64.3051 vengan", -31.4593, -64.3051);
    one("-31,4593 -64,3051", -31.4593, -64.3051);
    one("-31,4593; -64,3051", -31.4593, -64.3051);
    one("-31,4593, -64,3051", -31.4593, -64.3051);
    one("31.4593 S 64.3051 O", -31.4593, -64.3051);
    one("31°27'33.6\"S 64°18'18.5\"W", -31.459333, -64.305139);
    one("31°27' S, 64°18' O", -31.45, -64.3);
    one("geo:-31.4593,-64.3051", -31.4593, -64.3051);
    one("mirá https://maps.google.com/?q=-31.4593,-64.3051 ahí", -31.4593, -64.3051);
    one("https://www.google.com/maps/@-31.4593,-64.3051,15z", -31.4593, -64.3051);
    one("https://www.openstreetmap.org/?mlat=-31.4593&mlon=-64.3051#map=15/-31.4593/-64.3051", -31.4593, -64.3051);

    // Not coordinates (CoordsTest.noConfundeOtrosNumeros; "100.000 200.000 pesos" is allowed there, so not here)
    none("llego a las 15:30");
    none("919.875 MHz");
    none("SNR 6.25 dB");
    none("batería 3.7 V");
    none("son 2,5 km");
    none("1.2 2.3");

    // CoordsTest.dosEnUnMensaje
    checks++;
    {
        const std::string t = "de -31.4593, -64.3051 a -31.5000, -64.2000";
        const auto h = CalandriaCoords::find(t);
        if (h.size() != 2 || fabs(h[0].lat + 31.4593) > 1e-4 || fabs(h[1].lon + 64.2) > 1e-4)
            fail(t, "esperaba 2 pares, en orden");
        else
            printf("ok     (2 pares) %s\n", t.c_str());
    }

    // The other forms the family documents
    one("https://www.google.com/maps/place/-31.4593,-64.3051/data=x", -31.4593, -64.3051);
    one("https://maps.google.com/maps?ll=-31.4593,-64.3051&z=15", -31.4593, -64.3051);
    one("https://www.openstreetmap.org/#map=15/-31.4593/-64.3051", -31.4593, -64.3051);
    one("31,4593° S; 64,3051° O", -31.4593, -64.3051);
    one("31°27′33.6″S 64°18′18.5″W", -31.459333, -64.305139);
    one("-31.4593/-64.3051", -31.4593, -64.3051);
    one("Punto: -31.459328,-64.305152 ahí", -31.459328, -64.305152);
    // A point right after the longitude reads as more decimals, in the app and the base too: same here
    none("Punto: -31.459328,-64.305152.");
    none("0.000, 0.000");
    none("-91.0000 -64.3051");
    none("versión 2.8.3.522c038");

    printf("\n%d de %d bien\n", checks - failures, checks);
    return failures ? 1 : 0;
}
