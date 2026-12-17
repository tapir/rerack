// Every Int knob's display text reads back as the same raw value, so a value
// typed as shown lands where it was shown.
#include "format_checks.h"

namespace
{

KnobDef fixedDef (int min, int max, int def, int8_t decimals, const char* suffix,
                  const char* label = nullptr, int labelRaw = 0)
{
    return KnobDef { "field", "Fixed", min, max, def, RR_INT, RR_FIXED, nullptr, 0,
                     -1, decimals, suffix, label, labelRaw, 0, 0, nullptr, &getDevice (0) };
}

std::string fixedText (const KnobDef& knob, int raw)
{
    return formatKnobValue (knob, raw);
}

int fixedRead (const KnobDef& knob, const char* text)
{
    return parseKnobValue (knob, text);
}

} // namespace

int main()
{
    long values = 0;
    long mismatches = 0;

    for (int unit = 0; unit < kUnitCount; ++unit)
    {
        for (int index = 0; index < getEffectCount (unit); ++index)
        {
            const auto& info = getEffectInfo (unit, index);

            for (int knob = 0; knob < info.knobCount; ++knob)
            {
                const KnobDef& def = info.knobs[knob];
                if (def.kind != RR_INT)
                    continue;

                const KnobDef* link = def.link >= 0 ? &info.knobs[def.link] : nullptr;
                const int linkedMax = link != nullptr ? link->max : 0;

                for (int linked = 0; linked <= linkedMax; ++linked)
                {
                    for (int raw = def.min; raw <= def.max; ++raw, ++values)
                    {
                        const std::string text = formatKnobValue (def, raw, linked);
                        if (parseKnobValue (def, text.c_str(), linked) != raw)
                        {
                            if (++mismatches <= 10)
                                std::printf ("  %s %s: %d shows \"%s\"\n", info.key, def.field, raw, text.c_str());
                        }
                    }
                }
            }
        }
    }

    std::printf ("  %ld values\n", values);
    check (mismatches == 0, "every display text reads back as its raw value");

    {
        const KnobDef dec0 = fixedDef (-125, 125, 0, 0, "ms");
        const KnobDef dec1 = fixedDef (-125, 125, 0, 1, "ms");
        const KnobDef dec2 = fixedDef (-125, 125, 0, 2, "");
        const KnobDef dec3 = fixedDef (-125, 125, 0, 3, "s");
        const KnobDef bare = fixedDef (-125, 125, 0, 0, nullptr);
        const KnobDef off = fixedDef (-48, 48, 0, 0, "dB", "Off", -48);

        check (fixedText (dec0, 125) == "125 ms", "fixed 0 decimals with a suffix");
        check (fixedText (dec1, 125) == "12.5 ms", "fixed 1 decimal with a suffix");
        check (fixedText (dec2, 125) == "1.25", "fixed 2 decimals without a suffix");
        check (fixedText (dec3, -125) == "-0.125 s", "fixed 3 decimals and a negative value");
        check (fixedText (bare, 125) == "125", "fixed with a null suffix is a bare number");
        check (fixedText (off, -48) == "Off" && fixedText (off, 0) == "0 dB",
               "a label shows at its raw value and the number elsewhere");
        check (fixedRead (dec1, "12.5 ms") == 125 && fixedRead (dec3, "-0.125 s") == -125,
               "fixed text with its suffix reads back");
        check (fixedRead (off, "OFF") == -48 && fixedRead (off, "off") == -48,
               "a label reads back case-insensitively");

        bool roundTrip = true;
        for (int raw = -125; raw <= 125; ++raw)
        {
            roundTrip = roundTrip && fixedRead (dec1, fixedText (dec1, raw).c_str()) == raw;
            roundTrip = roundTrip && fixedRead (dec2, fixedText (dec2, raw).c_str()) == raw;
        }
        check (roundTrip, "fixed values round-trip through their text");

        const char* const items[] = { "C", "C#", "D" };
        const ChoiceList list { items, 3 };
        const KnobDef choice { "key", "Key", 5, 7, 5, RR_CHOICE, RR_PLAIN, &list, 0,
                               -1, 0, nullptr, nullptr, 0, 0, 0, nullptr, &getDevice (0) };
        check (formatKnobValue (choice, 6) == "C#" && parseKnobValue (choice, "c#") == 6,
               "a choice list with a non-zero minimum maps raw min + i");
    }

    std::printf ("%s\n", failures == 0 ? "knob_format_test: PASS" : "knob_format_test: FAIL");
    return failures == 0 ? 0 : 1;
}
