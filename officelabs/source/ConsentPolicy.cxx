/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

#include <officelabs/ConsentPolicy.hxx>

#include <rtl/character.hxx>
#include <rtl/ustrbuf.hxx>
#include <vcl/keycodes.hxx>

#include <unicode/uchar.h>

#include <algorithm>
#include <iterator>

namespace officelabs {

namespace {

const sal_Int32 MAX_NAME_CHARACTERS = 48;
/// Vietnamese and Thai need two on one letter.
const int MAX_MARKS_PER_CHARACTER = 2;

struct CodeRange
{
    sal_uInt32 nFirst;
    sal_uInt32 nLast;
};

bool isIn(const CodeRange* pBegin, const CodeRange* pEnd, sal_uInt32 c)
{
    return std::any_of(pBegin, pEnd,
                       [c](const CodeRange& r) { return c >= r.nFirst && c <= r.nLast; });
}

bool isSpaceLike(sal_uInt32 c)
{
    static const CodeRange aRanges[] = {
        { 0x0000, 0x0020 }, // C0 controls, tab and line breaks included
        { 0x007F, 0x00A0 }, // DEL, C1 controls, no-break space
        { 0x1680, 0x1680 }, { 0x2000, 0x200A },
        { 0x2028, 0x2029 }, // line and paragraph separator
        { 0x202F, 0x202F }, { 0x205F, 0x205F }, { 0x2800, 0x2800 }, { 0x3000, 0x3000 },
    };
    return isIn(std::begin(aRanges), std::end(aRanges), c);
}

/// Characters that take no space or change the direction of the text around
/// them. "Report[RLO]sdo.exe" reads as something it is not.
bool isInvisible(sal_uInt32 c)
{
    static const CodeRange aRanges[] = {
        { 0x00AD, 0x00AD }, { 0x034F, 0x034F }, { 0x061C, 0x061C }, { 0x115F, 0x1160 },
        { 0x17B4, 0x17B5 }, { 0x180B, 0x180F }, { 0x200B, 0x200F }, { 0x202A, 0x202E },
        { 0x2060, 0x206F }, { 0x3164, 0x3164 }, { 0xFE00, 0xFE0F }, { 0xFEFF, 0xFEFF },
        { 0xFFA0, 0xFFA0 }, { 0xFFF0, 0xFFFB }, { 0x1BCA0, 0x1BCA3 }, { 0x1D173, 0x1D17A },
        { 0xE0000, 0xE0FFF },
    };
    return isIn(std::begin(aRanges), std::end(aRanges), c);
}

/// Accents and the like, drawn over or under the character before them.
bool isMark(sal_uInt32 c)
{
    const int8_t nType = u_charType(static_cast<UChar32>(c));
    return nType == U_NON_SPACING_MARK || nType == U_ENCLOSING_MARK;
}

bool isDoubleQuote(sal_uInt32 c)
{
    static const CodeRange aRanges[] = {
        { 0x0022, 0x0022 }, { 0x00AB, 0x00AB }, { 0x00BB, 0x00BB }, { 0x201C, 0x201F },
        { 0x2033, 0x2033 }, { 0x2036, 0x2036 }, { 0x275D, 0x275E }, { 0x301D, 0x301F },
        { 0xFF02, 0xFF02 },
    };
    return isIn(std::begin(aRanges), std::end(aRanges), c);
}

std::vector<std::string_view> split(std::string_view aText, char cSeparator)
{
    std::vector<std::string_view> aParts;
    size_t nStart = 0;
    for (size_t nEnd; (nEnd = aText.find(cSeparator, nStart)) != std::string_view::npos;
         nStart = nEnd + 1)
        aParts.push_back(aText.substr(nStart, nEnd - nStart));
    aParts.push_back(aText.substr(nStart));
    return aParts;
}

OUString quoted(const OUString& rName) { return u"\u201C" + rName + u"\u201D"; }

OUString powerText(const std::string& rPower)
{
    if (rPower == "review")
        return u"run its text as it is saved now"_ustr;
    if (rPower == "accept_all")
        return u"change this document"_ustr;
    if (rPower == "raw_uno")
        return u"send direct UNO commands, which can reach other documents"_ustr;
    if (rPower == "force")
        return u"also run steps that may not be safe to repeat"_ustr;
    if (rPower == "cursor_relative")
        return u"work at the place where your cursor is"_ustr;
    return u"do something this window cannot explain: "_ustr + quoted(consentCleanName(rPower));
}

} // anonymous namespace

bool consentKeyMayPass(sal_uInt16 nKeyCode, bool bAllowHasFocus)
{
    switch (nKeyCode)
    {
        case KEY_TAB:
        case KEY_LEFT:
        case KEY_RIGHT:
        case KEY_UP:
        case KEY_DOWN:
        case KEY_SPACE:
        case KEY_ESCAPE:
            return true;
        case KEY_RETURN:
            return !bAllowHasFocus;
        default:
            return false;
    }
}

bool consentIdIsValid(std::string_view aId)
{
    return aId.size() >= 20 && aId.size() <= 64
           && std::all_of(aId.begin(), aId.end(), [](unsigned char c) {
                  return rtl::isAsciiAlphanumeric(c) || c == '_' || c == '-';
              });
}

bool consentPayloadMatches(std::string_view aPayload, std::string_view aChallengeId,
                           const ConsentQuestion& rShown)
{
    // Challenge.payload() in the agent's macro_consent.py: version, challenge,
    // macro, digest, powers, and four more lines.
    const std::vector<std::string_view> aLines = split(aPayload, '\n');
    if (aLines.size() != 9 || aLines[1] != aChallengeId || aLines[2] != rShown.sMacroId)
        return false;
    const std::vector<std::string_view> aSigned = split(aLines[4], ',');
    return std::equal(aSigned.begin(), aSigned.end(), rShown.aPowers.begin(),
                      rShown.aPowers.end());
}

OUString consentCleanName(std::string_view aUtf8)
{
    const OUString sRaw = OStringToOUString(aUtf8, RTL_TEXTENCODING_UTF8);
    OUStringBuffer aOut;
    sal_Int32 nCount = 0;
    int nMarksLeft = 0;
    bool bSpacePending = false;
    for (sal_Int32 i = 0; i < sRaw.getLength();)
    {
        const sal_uInt32 c = sRaw.iterateCodePoints(&i);
        if (isSpaceLike(c))
        {
            bSpacePending = nCount > 0;
            nMarksLeft = 0;
            continue;
        }
        if (isInvisible(c) || rtl::isSurrogate(c))
            continue;
        if (isMark(c))
        {
            if (nMarksLeft > 0)
            {
                aOut.appendUtf32(c);
                --nMarksLeft;
            }
            continue;
        }
        if (nCount + (bSpacePending ? 1 : 0) >= MAX_NAME_CHARACTERS)
        {
            aOut.append(u'\u2026');
            break;
        }
        if (bSpacePending)
        {
            aOut.append(u' ');
            ++nCount;
            bSpacePending = false;
        }
        aOut.appendUtf32(isDoubleQuote(c) ? u'\'' : c);
        ++nCount;
        nMarksLeft = MAX_MARKS_PER_CHARACTER;
    }
    return aOut.makeStringAndClear();
}

OUString consentPrompt(const ConsentQuestion& rQuestion)
{
    const OUString sName = consentCleanName(rQuestion.sMacroName);
    const OUString sTitle = consentCleanName(rQuestion.sDocumentTitle);

    OUStringBuffer aText;
    aText.append(u"Macro: ");
    if (sName.isEmpty())
        aText.append(u"without a name, number " + quoted(consentCleanName(rQuestion.sMacroId)));
    else
        aText.append(quoted(sName));
    aText.append(u"\nDocument: ");
    if (sTitle.isEmpty())
        aText.append(u"not stated");
    else
        aText.append(quoted(sTitle));

    aText.append(u"\n\nIt wants to:\n");
    for (const std::string& rPower : rQuestion.aPowers)
        aText.append(u"\u2022 " + powerText(rPower) + u"\n");

    aText.append(u"\nA macro you allow can do anything you can do on this computer. "
                 u"Allow it only if you started it and trust it.\n\n"
                 u"Your answer is for this one run.");
    return aText.makeStringAndClear();
}

} // namespace officelabs

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
