#ifndef slic3r_GUI_SearchableDropDown_hpp_
#define slic3r_GUI_SearchableDropDown_hpp_

#include <boost/date_time/posix_time/posix_time.hpp>
#include "../wxExtensions.hpp"
#include "DropDown.hpp"
#include "PopupWindow.hpp"

class TextInput;

// ORCA: Drop-down list with a search field on top that filters the items as you type.
// Used by ComboBox::SetSearchable(). Shares the combo box's items: with an empty search it shows
// them as DropDown does, separators and all; while searching, only the items that can be picked,
// each name once. Groups (Item::group_key) are not opened as sublists: their items are listed flat.
// Sends wxEVT_COMBOBOX (int = index into items) when an item is chosen, EVT_DROPDOWN_ITEM_ACTION
// (int = index) when an item's action icon is clicked, and EVT_DISMISS when it closes.
class SearchableDropDown : public PopupWindow
{
public:
    SearchableDropDown(wxWindow *parent, std::vector<DropDown::Item> &items);

    // Opens below (or above) the parent with the search field focused.
    // selection: index of the current item, checked and scrolled into view.
    // query: initial search text, e.g. the key that was typed on the closed combo box.
    void Open(int selection, wxString const &query = {});

    bool HasDismissLongTime() const;

    void Rescale();

protected:
    void OnDismiss() override;

private:
    friend class ComboBox; // for DismissAndNotify(), as with DropDown

    bool Pickable(int index) const;
    bool IsSeparator(int index) const;
    bool IsChecked(int index) const;
    void UpdateMatches();
    void MoveActive(int row, int step);
    void EnsureActiveVisible();
    void ScrollTo(int offset);
    void Choose(int row);
    void Close();
    int  RowAt(wxPoint const &pt) const;
    int  RowWidth() const;
    int  ActionLeft() const;
    int  TextLeft(int index) const;
    void UpdateToolTip(int row);
    void DrawSeparator(wxDC &dc, wxString const &text, int y, int width);
    void DrawMatchedText(wxDC &dc, wxString const &text, wxString const &full, std::vector<uint16_t> const &marks, int x, int y, wxColour const &color);
    int  PageRows() const;
    int  ListHeight() const;

    void OnSearchText(wxCommandEvent &evt);
    void OnCharHook(wxKeyEvent &evt);
    void OnPaint(wxPaintEvent &evt);
    void OnListPaint(wxPaintEvent &evt);
    void OnListMotion(wxMouseEvent &evt);
    void OnListLeftUp(wxMouseEvent &evt);
    void OnListWheel(wxMouseEvent &evt);

    std::vector<DropDown::Item> &      items;
    std::vector<std::wstring>          wide_texts;  // item texts as the fuzzy matcher reads them
    std::vector<std::wstring>          lower_texts; // lowercase item texts, for exact matches
    std::vector<int>                   rows;        // indices into items that the list shows, in order
    std::vector<std::vector<uint16_t>> highlights;  // per row: matched letter positions, sorted
    bool                               searching = false;

    TextInput *search = nullptr;
    wxWindow  *list   = nullptr;

    int selection     = -1; // index into items: the current value, drawn checked
    int active        = -1; // index into rows: the row Enter picks, follows mouse and arrow keys
    int offset        = 0;  // vertical scroll of the list, <= 0
    int row_height    = 0;
    int action_width  = 0;  // widest action icon, 0 if no item has one
    int tooltip_row   = -1; // row whose tooltip the list shows

    ScalableBitmap           check_bitmap;
    boost::posix_time::ptime dismiss_time;
};

#endif // !slic3r_GUI_SearchableDropDown_hpp_
