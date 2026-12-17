// A host sets the locale of its process. Every number the plugin writes as text or reads from
// text has to come out the same in a locale that writes numbers with a comma: the catalogs' knob
// text, the strips, the fixed latency and the tables tempo sync reads from them.

#include "BlockStrip.h"
#include "EffectCatalog.h"
#include "NumberText.h"
#include "ParamLayout.h"
#include "TimeSync.h"

#include <clocale>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
int failures = 0;

void check (bool condition, const std::string& label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label.c_str());
        ++failures;
    }
}

std::string number (double value)
{
    char text[48];
    formatNumber (text, sizeof (text), "%.9g", value);
    return text;
}

// One line per text the plugin writes and per value it reads back from one.
std::vector<std::string> everyText()
{
    std::vector<std::string> lines;

    for (int unit = 0; unit < kUnitCount; ++unit)
    {
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
        {
            const EffectInfo& info = getEffectInfo (unit, effect);

            for (int knob = 0; knob < info.knobCount; ++knob)
            {
                const KnobDef& def = info.knobs[knob];
                const std::string name = std::string (info.key) + "." + def.field;

                for (const int raw : { def.min, def.def, (def.min + def.max) / 2, def.max })
                {
                    const std::string text = formatKnobValue (def, raw);
                    lines.push_back (name + " " + std::to_string (raw) + " shows " + text + " and reads "
                                     + std::to_string (parseKnobValue (def, text.c_str())));
                }

                const SyncTable table (info, knob);
                std::string sync = name + " syncs as " + std::to_string ((int) table.kind()) + ":";
                for (int note = 1; note <= kSyncNotes && table.kind() != SyncKind::None; ++note)
                {
                    bool clamped = false;
                    sync += " " + std::to_string (table.rawFor (note, 500.0, 0, clamped)) + (clamped ? "!" : "");
                }

                lines.push_back (sync);
            }
        }
    }

    for (int control = 0; control < kStripControls; ++control)
    {
        const double low = stripMin (control);
        const double high = stripMax (control);

        for (const double value : { low, low + 0.37 * (high - low), 0.5 * (low + high), high })
        {
            const std::string text = formatStrip (control, value);
            lines.push_back ("strip " + std::to_string (control) + " shows " + text + " and reads "
                             + number (parseStrip (control, text.c_str())));
        }
    }

    for (const double ms : { kFixedLatencyMin, 12.5, kFixedLatencyDefault, kFixedLatencyMax })
    {
        const std::string text = formatFixedLatency (ms);
        lines.push_back ("fixed latency shows " + text + " and reads " + number (parseFixedLatency (text.c_str())));
    }

    return lines;
}

// The name of an installed locale that writes numbers with a comma, which it leaves set, or null.
const char* setCommaLocale()
{
    for (const char* name : { "de_DE.UTF-8", "fr_FR.UTF-8", "nl_NL.UTF-8", "tr_TR.UTF-8", "es_ES.UTF-8",
                              "it_IT.UTF-8", "pt_BR.UTF-8", "pl_PL.UTF-8", "ru_RU.UTF-8", "sv_SE.UTF-8" })
        if (std::setlocale (LC_ALL, name) != nullptr && std::strcmp (std::localeconv()->decimal_point, ",") == 0)
            return name;

    std::setlocale (LC_ALL, "C");
    return nullptr;
}

void testHelpers()
{
    char text[32];
    formatNumber (text, sizeof (text), "%.2f Hz", 1.5);
    check (std::string (text) == "1.50 Hz", "a number is written with a point");

    char* end = nullptr;
    const char* typed = "70.5 %";
    check (parseNumber (typed, &end) == 70.5 && end == typed + 4, "and read up to the end of its decimals");
}
} // namespace

int main()
{
    const std::vector<std::string> plain = everyText();
    check (plain.size() > 1000, "the catalogs, the strips and the latency settings give text to compare");
    testHelpers();

    if (const char* locale = setCommaLocale())
    {
        char probe[16];
        std::snprintf (probe, sizeof (probe), "%.1f", 0.5);
        check (std::string (probe) == "0,5", std::string ("printf writes a comma in ") + locale);

        testHelpers();

        const std::vector<std::string> localised = everyText();
        check (localised.size() == plain.size(), "the same texts exist in both locales");

        int different = 0;
        for (std::size_t line = 0; line < plain.size() && line < localised.size(); ++line)
        {
            if (plain[line] == localised[line])
                continue;

            if (++different <= 10)
                std::printf ("  [FAIL] in %s: %s\n         in C: %s\n", locale, localised[line].c_str(),
                             plain[line].c_str());
        }

        failures += different;
        std::printf ("  %d of %zu texts differ in %s from C\n", different, plain.size(), locale);
    }
    else
    {
        std::printf ("  no locale with a decimal comma is installed: checked in C only\n");
    }

    std::printf ("number_text_test: %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
