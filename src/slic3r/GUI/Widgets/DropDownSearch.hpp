#ifndef slic3r_GUI_DropDownSearch_hpp_
#define slic3r_GUI_DropDownSearch_hpp_

#include "DropDown.hpp"

#include <cstdint>
#include <vector>
#include <wx/string.h>

struct DropDownMatch
{
    int                   index;     // of the item
    std::vector<uint16_t> positions; // of the letters that matched in the item's label, in order
};

// The text a search result shows: the item's text, and its alias when that names something the text
// doesn't, such as the preset loaded in a numbered filament slot.
wxString dropdown_search_label(const DropDown::Item &item);

// Whether the two items can't be told apart. The AMS filament list has every favorite twice.
bool same_dropdown_item(const DropDown::Item &a, const DropDown::Item &b);

// The items to list for a query, best first; without a query, all that can be picked. An item is
// listed once. First come the names that start with the query, then those that contain it, then the
// items with all its words in their text, alias or group, then fuzzy matches, whose name has the
// letters of a word in order but not side by side ("plsk" finds "PLA Silk").
std::vector<DropDownMatch> match_dropdown_items(const std::vector<DropDown::Item> &items, const wxString &query);

#endif // !slic3r_GUI_DropDownSearch_hpp_
