#include <catch2/catch_test_macros.hpp>

#include "slic3r/GUI/Widgets/DropDown.hpp"
#include "slic3r/GUI/Widgets/DropDownSearch.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>
#include <wx/string.h>

namespace {

std::vector<DropDown::Item> make_items(std::initializer_list<const char *> names)
{
    std::vector<DropDown::Item> items;
    for (const char *name : names) {
        DropDown::Item item;
        item.text = wxString::FromUTF8(name);
        items.push_back(item);
    }
    return items;
}

std::vector<std::string> found(const std::vector<DropDown::Item> &items, const char *query)
{
    std::vector<std::string> names;
    for (const DropDownMatch &match : match_dropdown_items(items, wxString::FromUTF8(query)))
        names.push_back(items[match.index].text.utf8_string());
    return names;
}

using Names = std::vector<std::string>;

} // namespace

TEST_CASE("Dropdown search lists prefixes, then names that contain the query, then fuzzy matches", "[DropDownSearch]")
{
    const auto items = make_items({"Polymaker Texture", "Generic PETG", "PETG Basic", "ABS"});
    REQUIRE(found(items, "pet") == Names{"PETG Basic", "Generic PETG", "Polymaker Texture"});
}

TEST_CASE("Dropdown search ranks names with all the words above fuzzy matches", "[DropDownSearch]")
{
    const auto items = make_items({"Silver PLAtinum k", "Bambu PLA Silk"});
    REQUIRE(found(items, "silk pla") == Names{"Bambu PLA Silk", "Silver PLAtinum k"});
}

TEST_CASE("Dropdown search ignores case and accents typed in the query", "[DropDownSearch]")
{
    const auto items = make_items({"Generic PLA", "ABS"});
    REQUIRE(found(items, "pla") == Names{"Generic PLA"});
    REQUIRE(found(items, "pl\xC3\xA1") == Names{"Generic PLA"});
}

TEST_CASE("Dropdown search finds items by alias and by group", "[DropDownSearch]")
{
    auto items           = make_items({"1", "Basic"});
    items[0].alias       = "Overture TPU";
    items[1].group_label = "Bambu";
    REQUIRE(found(items, "tpu") == Names{"1"});
    REQUIRE(found(items, "bambu basic") == Names{"Basic"});
    REQUIRE(found(items, "xyz").empty());
}

TEST_CASE("Dropdown search without a query keeps the order and skips what can't be picked", "[DropDownSearch]")
{
    auto items     = make_items({"Favorites", "PLA", "ABS", "Locked"});
    items[0].style = DD_ITEM_STYLE_SPLIT_ITEM | DD_ITEM_STYLE_DISABLED;
    items[3].style = DD_ITEM_STYLE_DISABLED;
    REQUIRE(found(items, "") == Names{"PLA", "ABS"});
    REQUIRE(found(items, "  ") == Names{"PLA", "ABS"});
    REQUIRE(found(items, "locked").empty());
}

TEST_CASE("Dropdown search lists a repeated item once but keeps items that only share a name", "[DropDownSearch]")
{
    auto items = make_items({"PLA", "ABS", "PLA"});
    REQUIRE(found(items, "pla") == Names{"PLA"});
    items[2].tip = "PLA @Other printer";
    REQUIRE(found(items, "pla") == Names{"PLA", "PLA"});
}

TEST_CASE("Dropdown search marks the matched letters of the label", "[DropDownSearch]")
{
    using Positions = std::vector<uint16_t>;
    auto items      = make_items({"Generic PLA"});
    REQUIRE(match_dropdown_items(items, "pla").front().positions == Positions{8, 9, 10});
    REQUIRE(match_dropdown_items(items, "gpl").front().positions == Positions{0, 8, 9});

    // A numbered slot shows its preset after the number, so the marks move with it.
    items          = make_items({"1"});
    items[0].alias = "ABS";
    const auto label = dropdown_search_label(items[0]);
    const auto match = match_dropdown_items(items, "abs").front();
    REQUIRE(match.positions.size() == 3);
    REQUIRE(label.Mid(match.positions.front(), 3) == "ABS");
}

TEST_CASE("Dropdown search finds repetitive names without trying every way to match them", "[DropDownSearch]")
{
    std::vector<DropDown::Item> items(10);
    for (size_t i = 0; i < items.size(); ++i)
        items[i].text = wxString('a', 120 + i) + "b";

    // Trying every way takes over a second for one name, and the capped search well under a millisecond.
    const auto start = std::chrono::steady_clock::now();
    REQUIRE(match_dropdown_items(items, "aaaaaaaaaaaaaaaaaaab").size() == items.size());
    REQUIRE(std::chrono::steady_clock::now() - start < std::chrono::seconds(3));
}
