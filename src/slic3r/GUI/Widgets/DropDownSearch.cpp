#include "DropDownSearch.hpp"
#include "DropDown.hpp"

#include "slic3r/Utils/ASCIIFolding.hpp"

// The matcher of the settings search (Search.cpp). Its functions are static, so each file that uses
// it has a copy.
#define FTS_FUZZY_MATCH_IMPLEMENTATION
#include "slic3r/GUI/fts_fuzzy_match.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#include <wx/arrstr.h>
#include <wx/string.h>
#include <wx/tokenzr.h>

namespace {

const wxString ALIAS_SEPARATOR = L" \u2014 ";

bool alias_shown(const DropDown::Item &item) { return !item.alias.empty() && !item.alias.StartsWith(item.text); }

// A name an item is found by, and where the label shows it.
struct Name
{
    std::wstring text;
    std::wstring lower;
    size_t       label_pos;
    bool         shown;
};

struct Word
{
    std::wstring lower;
    std::wstring folded; // without accents, which the matcher ignores in names only
};

Word make_word(const wxString &text)
{
    Word word{text.Lower().ToStdWstring(), {}};
    for (wchar_t c : text.ToStdWstring()) {
        wchar_t folded[4];
        word.folded.append(folded, Slic3r::fold_to_ascii(c, folded));
    }
    if (word.folded.size() > size_t(fts::max_matches))
        word.folded.resize(fts::max_matches);
    return word;
}

void mark(std::vector<uint16_t> &positions, const Name &name, size_t from, size_t count)
{
    for (size_t i = from; name.shown && i < from + count && name.label_pos + i < fts::stopper; ++i)
        positions.push_back(uint16_t(name.label_pos + i));
}

} // namespace

wxString dropdown_search_label(const DropDown::Item &item)
{
    return alias_shown(item) ? item.text + ALIAS_SEPARATOR + item.alias : item.text;
}

bool same_dropdown_item(const DropDown::Item &a, const DropDown::Item &b)
{
    return a.text == b.text && a.alias == b.alias && a.group_key == b.group_key && a.tip == b.tip && a.data == b.data;
}

std::vector<DropDownMatch> match_dropdown_items(const std::vector<DropDown::Item> &items, const wxString &query)
{
    enum Tier { Prefix, Contains, Words, Fuzzy };
    struct Found
    {
        DropDownMatch match;
        Tier          tier;
        int           score;
    };

    const std::wstring whole = query.Strip(wxString::both).Lower().ToStdWstring();
    std::vector<Word>  words;
    for (const wxString &token : wxStringTokenize(query, " \t", wxTOKEN_STRTOK))
        words.push_back(make_word(token));

    std::vector<Found>                                                    found;
    std::set<std::tuple<wxString, wxString, wxString, wxString, void *>> seen; // as same_dropdown_item()
    for (size_t i = 0; i < items.size(); ++i) {
        const DropDown::Item &item = items[i];
        if (item.style & (DD_ITEM_STYLE_DISABLED | DD_ITEM_STYLE_SPLIT_ITEM))
            continue;
        if (!seen.emplace(item.text, item.alias, item.group_key, item.tip, item.data).second)
            continue;

        std::vector<Name> names{{item.text.ToStdWstring(), item.text.Lower().ToStdWstring(), 0, true}};
        if (!item.alias.empty())
            names.push_back({item.alias.ToStdWstring(), item.alias.Lower().ToStdWstring(),
                             names.front().text.size() + ALIAS_SEPARATOR.ToStdWstring().size(), alias_shown(item)});
        const std::wstring group = item.group_label.Lower().ToStdWstring();

        Found result{{int(i), {}}, Words, 0};
        auto &positions = result.match.positions;
        bool  matched   = true;
        for (const Word &word : words) {
            // Score the word against each name and keep the best one.
            constexpr int         NONE  = std::numeric_limits<int>::min();
            int                   best  = NONE;
            bool                  exact = false;
            std::vector<uint16_t> letters;
            for (const Name &name : names) {
                fts::pos_type at[fts::max_matches + 1]; // with room for the stopper
                int           score = 0;
                const size_t  pos   = name.lower.find(word.lower);
                const bool    here  = pos != std::wstring::npos;
                if (!fts::fuzzy_match(word.folded.c_str(), name.text.c_str(), score, at) && !here)
                    continue;
                if (std::make_pair(here, score) <= std::make_pair(exact, best) && best != NONE)
                    continue;
                best  = score;
                exact = here;
                letters.clear();
                if (here)
                    mark(letters, name, pos, word.lower.size());
                else
                    for (size_t k = 0; at[k] != fts::stopper; ++k)
                        mark(letters, name, at[k], 1);
            }
            if (!exact && group.find(word.lower) != std::wstring::npos)
                continue; // the group has the word itself, which beats scattered letters in a name
            if (best == NONE) {
                matched = false;
                break;
            }
            if (!exact)
                result.tier = Fuzzy;
            result.score += best;
            positions.insert(positions.end(), letters.begin(), letters.end());
        }
        if (!matched)
            continue;

        if (!words.empty()) {
            const Name *holder = nullptr;
            size_t      where  = std::wstring::npos;
            for (const Name &name : names) {
                const size_t pos = name.lower.find(whole);
                if (pos != std::wstring::npos && (holder == nullptr || (pos == 0 && where != 0))) {
                    holder = &name;
                    where  = pos;
                }
            }
            if (holder != nullptr) {
                result.tier = where == 0 ? Prefix : Contains;
                positions.clear();
                mark(positions, *holder, where, whole.size());
            }
        }
        std::sort(positions.begin(), positions.end());
        positions.erase(std::unique(positions.begin(), positions.end()), positions.end());
        found.push_back(std::move(result));
    }

    // Without a query everything ties, so the list keeps its order.
    std::stable_sort(found.begin(), found.end(),
                     [](const Found &a, const Found &b) { return a.tier != b.tier ? a.tier < b.tier : a.score > b.score; });

    std::vector<DropDownMatch> matches;
    matches.reserve(found.size());
    for (Found &result : found)
        matches.push_back(std::move(result.match));
    return matches;
}
