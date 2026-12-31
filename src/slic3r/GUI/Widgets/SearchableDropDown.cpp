#include "SearchableDropDown.hpp"
#include "Label.hpp"
#include "StateColor.hpp"
#include "TextInput.hpp"
#include "../I18N.hpp"

// The settings search (Search.cpp) uses the same matcher; its functions are static, so each
// file that defines this gets its own copy.
#define FTS_FUZZY_MATCH_IMPLEMENTATION
#include "../fts_fuzzy_match.h"

#include <wx/dcbuffer.h>
#include <wx/display.h>
#include <wx/sizer.h>
#include <wx/tokenzr.h>

#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif

#include <algorithm>
#include <set>

namespace {

constexpr int MAX_VISIBLE_ROWS = 12;

// Colors follow DropDown so both lists look the same; mapped for dark mode at paint time.
wxColour themed(unsigned long rgb)
{
    return StateColor::darkModeColorFor(wxColour((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff));
}

wxSize bitmap_size(wxBitmap const &bmp)
{
#ifdef __APPLE__
    return bmp.GetScaledSize();
#else
    return bmp.GetSize();
#endif
}

} // namespace

SearchableDropDown::SearchableDropDown(wxWindow *parent, std::vector<DropDown::Item> &items)
    : items(items)
{
    PopupWindow::Create(parent, wxBORDER_NONE | wxPU_CONTAINS_CONTROLS);
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetBackgroundColour(*wxWHITE);
    SetFont(Label::Body_14);
    check_bitmap = ScalableBitmap(this, "checked", 16);

    search = new TextInput(this, wxEmptyString, wxEmptyString, "search");
    search->SetIconSpacing(FromDIP(6));
    search->GetTextCtrl()->SetHint(_L("Search"));

    list = new wxWindow(this, wxID_ANY);
    list->SetBackgroundStyle(wxBG_STYLE_PAINT);
    list->SetFont(Label::Body_14);

    // Two children, so wxPopupTransientWindow tracks the mouse on the popup itself and
    // lets clicks through to the search field and the list.
    auto sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(search, 0, wxEXPAND | wxALL, FromDIP(6));
    // 1 physical pixel, not FromDIP: it keeps the list off the 1 px border OnPaint draws.
    sizer->Add(list, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 1);
    SetSizer(sizer);

    Bind(wxEVT_PAINT, &SearchableDropDown::OnPaint, this);
    search->GetTextCtrl()->Bind(wxEVT_TEXT, &SearchableDropDown::OnSearchText, this);
    // Char hook, not key down: it comes first, so Escape closes this list and not the dialog under it.
    Bind(wxEVT_CHAR_HOOK, &SearchableDropDown::OnCharHook, this);
    list->Bind(wxEVT_PAINT, &SearchableDropDown::OnListPaint, this);
    list->Bind(wxEVT_MOTION, &SearchableDropDown::OnListMotion, this);
    list->Bind(wxEVT_LEFT_UP, &SearchableDropDown::OnListLeftUp, this);
    list->Bind(wxEVT_MOUSEWHEEL, &SearchableDropDown::OnListWheel, this);
}

void SearchableDropDown::Open(int selection, wxString const &query)
{
    this->selection = selection >= 0 && selection < int(items.size()) ? selection : -1;
    wide_texts.clear();
    lower_texts.clear();
    for (auto const &item : items) {
        wide_texts.push_back(item.text.ToStdWstring());
        lower_texts.push_back(item.text.Lower().ToStdWstring());
    }

    // Row height as in DropDown: the tallest of text, check mark and item icons, plus padding.
    {
        int content  = std::max(list->GetCharHeight(), check_bitmap.GetBmpSize().y);
        action_width = 0;
        for (auto const &item : items) {
            if (item.icon.IsOk())
                content = std::max(content, bitmap_size(item.icon).y);
            if (item.action_icon.IsOk()) {
                wxSize size  = bitmap_size(item.action_icon);
                content      = std::max(content, size.y);
                action_width = std::max(action_width, size.x);
            }
        }
        row_height = content + FromDIP(10);
    }

    // The list keeps the height it opens with while the user types, so the popup does not
    // jump around; fewer rows only if the screen has no room for them, but never fewer than two.
    wxWindow *owner   = GetParent();
    int       gap     = FromDIP(6);
    wxPoint   origin  = owner->ClientToScreen(wxPoint(0, -gap));
    wxSize    anchor  = {0, owner->GetSize().y + 2 * gap};
    wxRect    display = wxDisplay(owner).GetClientArea();
    int       room    = std::max(display.GetBottom() - (origin.y + anchor.y), origin.y - display.GetTop()) - gap;
    int       chrome  = search->GetSize().y + 2 * FromDIP(6) + 1;
    int       count   = std::clamp((int) items.size(), 2, MAX_VISIBLE_ROWS);
    while (count > 2 && chrome + count * row_height > room)
        --count;

    wxSize size(std::max(owner->GetSize().x, FromDIP(200)), chrome + count * row_height);
    SetSize(size);
#ifdef __WXGTK__
    // Gtk has a wrapper window for popup widget, as in DropDown::messureSize()
    gtk_window_resize(GTK_WINDOW(m_widget), size.x, size.y);
#endif
    Layout();
    Position(origin, anchor);

    search->GetTextCtrl()->ChangeValue(query);
    UpdateMatches();

#ifdef __WXMSW__
    PopupWindow::Popup(search->GetTextCtrl());
#else
    // Not passed to Popup(): there the focus handler would dismiss the popup on every typed key.
    PopupWindow::Popup();
#endif
#ifdef __WXOSX__
    // Popups are shown without activating, so the keys would still go to the window under this one:
    // the first one typed would land in the search field, the next ones in the dialog, and Escape
    // would close the dialog. Raise() makes this popup the key window, which other popups must not
    // do, so the search field gets the keys; the window under it gets them back when this one closes.
    Raise();
#endif
    search->GetTextCtrl()->SetFocus();
    search->GetTextCtrl()->SetInsertionPointEnd();
}

bool SearchableDropDown::HasDismissLongTime() const
{
    auto now = boost::posix_time::microsec_clock::universal_time();
    return !IsShown() && (now - dismiss_time).total_milliseconds() >= 20;
}

void SearchableDropDown::Rescale()
{
    check_bitmap.msw_rescale();
    search->SetIconSpacing(FromDIP(6));
    search->Rescale();
}

void SearchableDropDown::OnDismiss()
{
    dismiss_time = boost::posix_time::microsec_clock::universal_time();
    wxCommandEvent e(EVT_DISMISS);
    e.SetEventObject(this);
    GetEventHandler()->ProcessEvent(e);
}

// Separators and disabled items show in the list but can't be picked, as in DropDown.
bool SearchableDropDown::Pickable(int index) const
{
    return index >= 0 && index < int(items.size()) && !(items[index].style & (DD_ITEM_STYLE_DISABLED | DD_ITEM_STYLE_SPLIT_ITEM));
}

bool SearchableDropDown::IsSeparator(int index) const
{
    return index >= 0 && index < int(items.size()) && (items[index].style & DD_ITEM_STYLE_SPLIT_ITEM);
}

// An item can be listed twice, as the AMS filament list does with favorites. Search results list
// each name once, so there any row with the current value's name is checked.
bool SearchableDropDown::IsChecked(int index) const
{
    if (selection < 0 || index < 0 || index >= int(items.size()))
        return false;
    return index == selection || (searching && items[index].text == items[selection].text);
}

// Items where the query appears as typed come first: those that start with it, then those that
// contain it. Then fuzzy matches, as in the settings search: the letters of each typed word
// have to appear in the item in that order, not necessarily next to each other, so "plsk" finds
// "PLA Silk"; case and accents are ignored and words can come in any order. Within each group
// the best scores come first; ties keep the list order.
void SearchableDropDown::UpdateMatches()
{
    enum Tier { Prefix, Contains, Fuzzy };
    struct Found
    {
        int                   index;
        Tier                  tier;
        int                   score;
        std::vector<uint16_t> positions; // letters of the item that matched, for highlighting
    };

    wxString      query = search->GetTextCtrl()->GetValue();
    std::wstring  exact = query.Strip(wxString::both).Lower().ToStdWstring();
    wxArrayString words = wxStringTokenize(query, " \t");
    searching           = !words.IsEmpty();

    rows.clear();
    highlights.clear();
    if (!searching) {
        // The whole list, as DropDown shows it.
        for (int i = 0; i < int(items.size()); ++i) {
            rows.push_back(i);
            highlights.emplace_back();
        }
    } else {
        std::vector<Found>     found;
        std::set<std::wstring> seen;
        for (int i = 0; i < int(items.size()) && i < int(wide_texts.size()); ++i) {
            if (!Pickable(i) || wide_texts[i].empty() || !seen.insert(wide_texts[i]).second)
                continue;
            Found item{i, Fuzzy, 0, {}};
            bool  ok = true;
            for (size_t w = 0; ok && w < words.size(); ++w) {
                // The matcher folds accents in the item only, so fold the typed word too: "plá" finds "PLA".
                std::wstring word;
                for (wchar_t c : words[w].ToStdWstring()) {
                    wchar_t folded[4];
                    word.append(folded, Slic3r::fold_to_ascii(c, folded));
                }
                if (word.size() > size_t(fts::max_matches))
                    word.resize(fts::max_matches);
                fts::pos_type positions[fts::max_matches + 1]; // room for the stopper
                int           score = 0;
                ok = fts::fuzzy_match(word.c_str(), wide_texts[i].c_str(), score, positions);
                if (ok) {
                    item.score += score;
                    for (int k = 0; positions[k] != fts::stopper; ++k)
                        item.positions.push_back(positions[k]);
                }
            }
            size_t at = exact.empty() ? std::wstring::npos : lower_texts[i].find(exact);
            if (at != std::wstring::npos) {
                // Highlight the typed text itself, not the letters the fuzzy matcher happened to pick.
                item.tier = at == 0 ? Prefix : Contains;
                item.positions.clear();
                for (size_t k = at; k < at + exact.size() && k <= fts::stopper - 1; ++k)
                    item.positions.push_back(uint16_t(k));
                ok = true;
            }
            if (ok)
                found.push_back(std::move(item));
        }
        std::stable_sort(found.begin(), found.end(),
                         [](Found const &a, Found const &b) { return a.tier != b.tier ? a.tier < b.tier : a.score > b.score; });
        for (auto &item : found) {
            std::sort(item.positions.begin(), item.positions.end());
            item.positions.erase(std::unique(item.positions.begin(), item.positions.end()), item.positions.end());
            rows.push_back(item.index);
            highlights.push_back(std::move(item.positions));
        }
    }

    // Without a query, start on the current value; while searching, on the best (first) match.
    active = -1;
    if (!searching && selection >= 0) {
        auto it = std::find(rows.begin(), rows.end(), selection);
        if (it != rows.end())
            active = int(it - rows.begin());
    }
    for (int r = 0; active < 0 && r < int(rows.size()); ++r)
        if (Pickable(rows[r]))
            active = r;

    offset = 0;
    EnsureActiveVisible();
    UpdateToolTip(-1); // rows moved under the mouse
    list->Refresh();
}

// Makes the first pickable row from `row` on, going by `step`, the active one; if there is none
// that way, the nearest one the other way.
void SearchableDropDown::MoveActive(int row, int step)
{
    if (rows.empty())
        return;
    row = std::clamp(row, 0, int(rows.size()) - 1);
    int r = row;
    while (r >= 0 && r < int(rows.size()) && !Pickable(rows[r]))
        r += step;
    if (r < 0 || r >= int(rows.size())) {
        r = row;
        while (r >= 0 && r < int(rows.size()) && !Pickable(rows[r]))
            r -= step;
        if (r < 0 || r >= int(rows.size()))
            return;
    }
    if (r == active)
        return;
    active = r;
    EnsureActiveVisible();
    list->Refresh();
}

void SearchableDropDown::EnsureActiveVisible()
{
    if (active < 0)
        return;
    // Scrolling up to the first row under a separator shows the separator too.
    int first  = active > 0 && IsSeparator(rows[active - 1]) ? active - 1 : active;
    int height = ListHeight();
    if (offset + first * row_height < 0)
        ScrollTo(-first * row_height);
    else if (offset + (active + 1) * row_height > height)
        ScrollTo(height - (active + 1) * row_height);
}

void SearchableDropDown::ScrollTo(int new_offset)
{
    int lowest = std::min(0, ListHeight() - int(rows.size()) * row_height);
    new_offset = std::clamp(new_offset, lowest, 0);
    if (new_offset == offset)
        return;
    offset = new_offset;
    list->Refresh();
}

void SearchableDropDown::Choose(int row)
{
    if (row < 0 || row >= int(rows.size()) || !Pickable(rows[row]))
        return;
    int index = rows[row];
    Close();
    wxCommandEvent e(wxEVT_COMBOBOX, GetId());
    e.SetEventObject(this);
    e.SetInt(index);
    e.SetString(items[index].text);
    GetEventHandler()->ProcessEvent(e);
}

void SearchableDropDown::Close()
{
    DismissAndNotify();
    GetParent()->SetFocus(); // the search field had it; give it back to the combo box
}

int SearchableDropDown::RowAt(wxPoint const &pt) const
{
    if (row_height <= 0 || pt.y < 0 || pt.y >= ListHeight())
        return -1;
    int row = (pt.y - offset) / row_height;
    return row < int(rows.size()) ? row : -1;
}

// Width of the rows: the list, less the position bar when it scrolls.
int SearchableDropDown::RowWidth() const
{
    wxSize size = list->GetClientSize();
    return size.x - (int(rows.size()) * row_height > size.y ? FromDIP(8) : 0);
}

// Left edge of the column that holds the action icons, as in DropDown::actionColumn(). The row
// width when no item has one.
int SearchableDropDown::ActionLeft() const
{
    return action_width > 0 ? RowWidth() - action_width - FromDIP(16) : RowWidth();
}

int SearchableDropDown::TextLeft(int index) const
{
    int x = FromDIP(5);
    if (check_bitmap.bmp().IsOk())
        x += check_bitmap.GetBmpSize().x + FromDIP(5);
    if (index >= 0 && index < int(items.size()) && items[index].icon.IsOk())
        x += bitmap_size(items[index].icon).x + FromDIP(5);
    return x;
}

int SearchableDropDown::PageRows() const { return row_height > 0 ? std::max(1, ListHeight() / row_height) : 1; }

int SearchableDropDown::ListHeight() const { return list->GetClientSize().y; }

void SearchableDropDown::OnSearchText(wxCommandEvent &evt)
{
    // Not skipped: the text event would otherwise climb up to the combo box and its dialog.
    UpdateMatches();
}

void SearchableDropDown::OnCharHook(wxKeyEvent &evt)
{
    switch (evt.GetKeyCode()) {
    case WXK_DOWN:
    case WXK_NUMPAD_DOWN: MoveActive(active + 1, 1); break;
    case WXK_UP:
    case WXK_NUMPAD_UP: MoveActive(active - 1, -1); break;
    case WXK_PAGEDOWN:
    case WXK_NUMPAD_PAGEDOWN: MoveActive(active + PageRows(), 1); break;
    case WXK_PAGEUP:
    case WXK_NUMPAD_PAGEUP: MoveActive(active - PageRows(), -1); break;
    case WXK_RETURN:
    case WXK_NUMPAD_ENTER: Choose(active); break;
    case WXK_ESCAPE: Close(); break;
    case WXK_TAB: {
        wxWindow *owner = GetParent();
        Close();
        owner->Navigate(evt.ShiftDown() ? wxNavigationKeyEvent::IsBackward : wxNavigationKeyEvent::IsForward);
        break;
    }
    default: evt.Skip(); break;
    }
}

void SearchableDropDown::OnPaint(wxPaintEvent &evt)
{
    wxAutoBufferedPaintDC dc(this);
    wxSize                size = GetClientSize();
    dc.SetPen(wxPen(themed(0xDBDBDB)));
    dc.SetBrush(wxBrush(themed(0xFFFFFF)));
    dc.DrawRectangle(0, 0, size.x, size.y);
    // Divider between the search field and the list.
    int y = list->GetPosition().y - 1;
    dc.DrawLine(0, y, size.x, y);
}

void SearchableDropDown::OnListPaint(wxPaintEvent &evt)
{
    wxAutoBufferedPaintDC dc(list);
    wxSize                size = list->GetClientSize();
    dc.SetPen(*wxTRANSPARENT_PEN);
    dc.SetBrush(wxBrush(themed(0xFFFFFF)));
    dc.DrawRectangle(0, 0, size.x, size.y);
    dc.SetFont(list->GetFont());

    if (rows.empty()) {
        wxString message = _L("No results found");
        wxSize   extent  = dc.GetTextExtent(message);
        dc.SetTextForeground(themed(0x6B6B6B));
        dc.DrawText(message, (size.x - extent.x) / 2, (std::min(size.y, row_height * 2) - extent.y) / 2);
        return;
    }

    int  total       = int(rows.size()) * row_height;
    int  row_width   = RowWidth();
    int  action_left = ActionLeft();
    auto check_size  = check_bitmap.GetBmpSize();

    for (int r = std::max(0, -offset / row_height); r < int(rows.size()); ++r) {
        int y = offset + r * row_height;
        if (y >= size.y)
            break;
        int index = rows[r];
        if (index >= int(items.size()))
            continue; // the combo box's items changed while the list was open
        auto &item = items[index];
        if (IsSeparator(index)) {
            DrawSeparator(dc, item.text, y, row_width);
            continue;
        }
        bool checked = IsChecked(index);

        // Same look as DropDown: the current value is filled, the active row is outlined.
        if (checked || r == active) {
            wxRect rect(0, y, row_width, row_height);
            rect.Deflate(FromDIP(4), FromDIP(1));
            dc.SetBrush(wxBrush(checked ? themed(0xBFE1DE) : themed(0xFFFFFF)));
            dc.SetPen(wxPen(r == active ? themed(0x009688) : themed(0xBFE1DE)));
            dc.DrawRectangle(rect);
        }

        int x = FromDIP(5);
        if (checked && check_bitmap.bmp().IsOk())
            dc.DrawBitmap(check_bitmap.bmp(), x, y + (row_height - check_size.y) / 2);
        if (item.icon.IsOk()) {
            int icon_x = x + (check_bitmap.bmp().IsOk() ? check_size.x + FromDIP(5) : 0);
            dc.DrawBitmap(item.icon, icon_x, y + (row_height - bitmap_size(item.icon).y) / 2);
        }
        if (item.action_icon.IsOk()) {
            wxSize action = bitmap_size(item.action_icon);
            dc.DrawBitmap(item.action_icon, row_width - action.x - FromDIP(8), y + (row_height - action.y) / 2);
        }

        // Dimmed items can still be picked; like disabled ones, they are drawn gray.
        bool     gray   = !Pickable(index) || (item.style & DD_ITEM_STYLE_DIMMED);
        wxString text   = item.text;
        x               = TextLeft(index);
        int      width  = action_left - FromDIP(5) - x;
        wxSize   extent = dc.GetTextExtent(text);
        if (extent.x > width)
            text = wxControl::Ellipsize(text, dc, wxELLIPSIZE_END, width);
        DrawMatchedText(dc, text, item.text, highlights[r], x, y + (row_height - extent.y) / 2, themed(gray ? 0xACACAC : 0x363636));
    }

    // Position bar, as DropDown draws it.
    if (total > size.y) {
        wxRect bar(size.x - FromDIP(6), -offset * size.y / total, FromDIP(4), std::max(size.y * size.y / total, FromDIP(8)));
        dc.SetPen(wxPen(themed(0xDBDBDB)));
        dc.SetBrush(wxBrush(*wxLIGHT_GREY));
        dc.DrawRoundedRectangle(bar, 2);
    }
}

// A separator row, drawn as DropDown draws one: its text small and gray, then a line to the edge.
void SearchableDropDown::DrawSeparator(wxDC &dc, wxString const &text, int y, int width)
{
    wxFont font = list->GetFont();
    font.SetPointSize(font.GetPointSize() - 3);
    dc.SetFont(font);
    dc.SetTextForeground(wxColour(172, 172, 172));
    dc.SetPen(wxPen(wxColour(166, 169, 170)));

    int spacing = FromDIP(8);
    int x       = FromDIP(5);
    if (!text.empty()) {
        wxString label  = text;
        wxSize   extent = dc.GetTextExtent(label);
        if (extent.x > width - x - 2 * spacing) {
            label  = wxControl::Ellipsize(label, dc, wxELLIPSIZE_END, width - x - 2 * spacing);
            extent = dc.GetTextExtent(label);
        }
        int text_y = y + (row_height - extent.y) / 2;
        dc.DrawText(label, x, text_y);
        dc.DrawLine(x + extent.x + spacing, text_y + extent.y / 2, width - spacing, text_y + extent.y / 2);
    } else {
        dc.DrawLine(x, y + row_height / 2, width - spacing, y + row_height / 2);
    }
    dc.SetFont(list->GetFont());
}

// The full name on hover when the row under the mouse has to cut it short, else the item's own tip.
void SearchableDropDown::UpdateToolTip(int row)
{
    int      index = row >= 0 && row < int(rows.size()) ? rows[row] : -1;
    wxString tip;
    if (index >= 0 && index < int(items.size()) && !IsSeparator(index)) {
        if (TextLeft(index) + list->GetTextExtent(items[index].text).x > ActionLeft() - FromDIP(5))
            tip = items[index].text;
        else
            tip = items[index].tip;
    }
    if (tip.empty())
        row = -1;
    if (row == tooltip_row)
        return;
    tooltip_row = row;
    if (row >= 0)
        list->SetToolTip(tip);
    else
        list->UnsetToolTip();
}

// Draws an item with the letters the search matched in Orca green. text may be the item cut
// short with an ellipsis; only the part it shares with the full item is highlighted.
void SearchableDropDown::DrawMatchedText(
    wxDC &dc, wxString const &text, wxString const &full, std::vector<uint16_t> const &marks, int x, int y, wxColour const &color)
{
    if (marks.empty()) {
        dc.SetTextForeground(color);
        dc.DrawText(text, x, y);
        return;
    }
    size_t shared = 0;
    while (shared < text.length() && shared < full.length() && text[shared] == full[shared])
        ++shared;
    auto marked = [&](size_t pos) { return pos < shared && std::binary_search(marks.begin(), marks.end(), uint16_t(pos)); };

    wxColour accent = themed(0x009688);
    for (size_t start = 0; start < text.length();) {
        bool   on  = marked(start);
        size_t end = start + 1;
        while (end < text.length() && marked(end) == on)
            ++end;
        wxString run = text.Mid(start, end - start);
        dc.SetTextForeground(on ? accent : color);
        dc.DrawText(run, x, y);
        x += dc.GetTextExtent(run).x;
        start = end;
    }
}

void SearchableDropDown::OnListMotion(wxMouseEvent &evt)
{
    if (!IsShown())
        return;
    int row = RowAt(evt.GetPosition());
    UpdateToolTip(row);
    if (row < 0 || row == active || !Pickable(rows[row]))
        return;
    active = row;
    list->Refresh();
}

void SearchableDropDown::OnListLeftUp(wxMouseEvent &evt)
{
    if (!IsShown()) // a stray click after the list closed (macOS)
        return;
    int row = RowAt(evt.GetPosition());
    if (row < 0 || !Pickable(rows[row]))
        return;
    int index = rows[row];
    // A click on the item's action icon (the AMS list's favorite star) runs the action and keeps
    // the list open, as in DropDown.
    if (items[index].action_icon.IsOk() && evt.GetX() >= ActionLeft() && evt.GetX() < RowWidth()) {
        wxCommandEvent e(EVT_DROPDOWN_ITEM_ACTION, GetId());
        e.SetEventObject(this);
        e.SetInt(index);
        e.SetString(items[index].text);
        GetEventHandler()->ProcessEvent(e);
        list->Refresh(); // the handler may have swapped the icon
        return;
    }
    Choose(row);
}

void SearchableDropDown::OnListWheel(wxMouseEvent &evt)
{
    if (!IsShown())
        return;
    ScrollTo(offset + evt.GetWheelRotation());
    int row = RowAt(evt.GetPosition());
    UpdateToolTip(row);
    if (row >= 0 && row != active && Pickable(rows[row])) {
        active = row;
        list->Refresh();
    }
}
