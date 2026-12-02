#include "stdafx.h"
#include "WxBlockPanelMFC.h"
#include "wx/imaglist.h"
#include "BlockWorker.h"
#include "DragNDrop.h"
#include <wx/msw/regconf.h>

//---------------------------------------------------------------------
// WxBlockPanel
IMPLEMENT_DYNAMIC_CLASS(WxBlockPanel, wxPanel)

BEGIN_EVENT_TABLE(WxBlockPanel, wxPanel)
EVT_CHOICE(XRCID("ID_CHOICE"), WxBlockPanel::OnChoiceSelected)
EVT_BUTTON(XRCID("ID_ADD_BUTTON"), WxBlockPanel::OnAddButtonClick)
EVT_LIST_ITEM_SELECTED(XRCID("ID_LISTCTRL"), WxBlockPanel::OnListctrlSelected)
EVT_LIST_BEGIN_DRAG(XRCID("ID_LISTCTRL"), WxBlockPanel::OnListctrlBeginDrag)
EVT_DIRCTRL_SELECTIONCHANGED(XRCID("ID_DIRCTRL"), WxBlockPanel::OnDirCtrlSelectionChanged)
END_EVENT_TABLE()

WxBlockPanel::WxBlockPanel()
{
    Init();
}

WxBlockPanel::WxBlockPanel(wxWindow* parent, wxWindowID id, const wxPoint& pos, const wxSize& size, long style)
{
    Init();
    Create(parent, id, pos, size, style);
    InitDialog();
}

bool WxBlockPanel::Create(wxWindow* parent, wxWindowID id, const wxPoint& pos, const wxSize& size, long style)
{
    CAcModuleResourceOverride rsrc;
    SetExtraStyle(wxWS_EX_VALIDATE_RECURSIVELY);
    SetParent(parent);
    CreateControls();
    if (GetSizer())
    {
        GetSizer()->SetSizeHints(this);
    }
    Centre();
    return true;
}

WxBlockPanel::~WxBlockPanel()
{
}

void WxBlockPanel::Init()
{
}

void WxBlockPanel::Uninit()
{
    m_selectedDb.reset();
}

bool WxBlockPanel::initDatabase(const wxString& selectedPath)
{
    m_selectedDb.reset(new AcDbDatabase(Adesk::kFalse, Adesk::kTrue));
    if (auto es = m_selectedDb->readDwgFile((const wchar_t*)selectedPath, _SH_DENYNO); es != Acad::eOk)
    {
        acutPrintf(L"\nError %ls - Failed to open drawing", acadErrorStatusText(es));
        return false;
    }
    if (auto es = m_selectedDb->closeInput(true); es != Acad::eOk)
    {
        acutPrintf(L"\nError %ls - Failed to close database", acadErrorStatusText(es));
        return false;
    }
    return true;
}

void WxBlockPanel::CreateControls()
{
    CAcModuleResourceOverride rsrc;

    // read assign from .XRC
    if (!wxXmlResource::Get()->LoadPanel(this, GetParent(), wxT("ID_BLOCKMAN")))
        wxLogError(wxT("Missing wxXmlResource::Get()->Load() in OnInit()?"));

    m_staticPreviewCtrl = XRCCTRL(*this, "ID_STATIC_PREVIEW", wxStaticBitmap);
    m_choiceCtrl = XRCCTRL(*this, "ID_CHOICE", wxChoice);
    m_addButtonCtrl = XRCCTRL(*this, "ID_ADD_BUTTON", wxButton);
    m_rotationTextCtrl = XRCCTRL(*this, "ID_ROTATION_TEXTCTRL", wxTextCtrl);
    m_scaleTextCtrl = XRCCTRL(*this, "ID_SCALE_TEXTCTRL", wxTextCtrl);
    m_dirCtrl = XRCCTRL(*this, "ID_DIRCTRL", wxGenericDirCtrl);
    m_listCtrl = XRCCTRL(*this, "ID_LISTCTRL", wxListCtrl);
    m_rosCheckBoxCtrl = XRCCTRL(*this, "ID_CHECKBOX_ROS", wxCheckBox);
    m_sosCheckBoxCtrl = XRCCTRL(*this, "ID_CHECKBOX_SOS", wxCheckBox);

    // Bind
    if (m_dirCtrl)
    {
        wxTreeCtrl* internalTree = m_dirCtrl->GetTreeCtrl();
        if (internalTree)
            internalTree->Bind(wxEVT_TREE_ITEM_RIGHT_CLICK, &WxBlockPanel::OnDirCtrlRightClick, this);
    }
    m_choiceCtrl->Bind(wxEVT_RIGHT_DOWN, &WxBlockPanel::OnChoiceRightClick, this);
    m_listCtrl->Bind(wxEVT_LEFT_DCLICK, &WxBlockPanel::OnListCtrlLeftDClick, this);
    m_staticPreviewCtrl->Bind(wxEVT_LEFT_DCLICK, &WxBlockPanel::OnPreviewLeftDClick, this);
    m_choiceCtrl->Bind(wxEVT_CHOICE, &WxBlockPanel::OnChoiceChanged, this);

    //theme
    const auto bkclr = wxColour(RGB(45, 45, 45));
    m_rotationTextCtrl->SetBackgroundColour(bkclr);
    m_scaleTextCtrl->SetBackgroundColour(bkclr);

    LoadChoiceSetting();
}

void WxBlockPanel::InitDialog()
{
    CAcModuleResourceOverride rsrc;
    wxRect parentRect = GetParent()->GetRect();
    SetSize(parentRect);
    this->Update();
}

void WxBlockPanel::OnChoiceSelected(wxCommandEvent& event)
{
    CAcModuleResourceOverride rsrc;
    wxString folderPath = event.GetString();
    if (!folderPath.IsEmpty())
    {
        NavigateToFolder(folderPath);
    }
    event.Skip();
}

void WxBlockPanel::OnAddButtonClick(wxCommandEvent& event)
{
    CAcModuleResourceOverride rsrc;
    wxDirDialog dirDlg(this,
        "Choose a Folder",
        m_dirCtrl->GetPath(),
        wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);

    if (dirDlg.ShowModal() == wxID_OK)
    {
        wxString result = dirDlg.GetPath();

        if (int existingIndex = m_choiceCtrl->FindString(result); existingIndex == wxNOT_FOUND)
        {
            int newIndex = m_choiceCtrl->Append(result);
            m_choiceCtrl->SetSelection(newIndex);
        }
        else
        {
            m_choiceCtrl->SetSelection(existingIndex);
        }
        NavigateToFolder(result);
        SaveChoiceSetting();
    }
}

void WxBlockPanel::OnDirCtrlSelectionChanged(wxTreeEvent& event)
{
    struct CachedFileData {
        wxBitmap modelPreview;
        BlockInfoArray blockInfo;
    };
    static std::unordered_map<wxString, CachedFileData> sessionCache;

    AcAxDocLock lock;
    CAcModuleResourceOverride rsrc;
    wxGenericDirCtrl* dirCtrl = wxDynamicCast(event.GetEventObject(), wxGenericDirCtrl);

    if (!dirCtrl)
    {
        m_selectedDb.reset();
        event.Skip();
        return;
    }

    wxString selectedPath = dirCtrl->GetPath();
    if (selectedPath.IsEmpty() || !selectedPath.EndsWith(".dwg"))
    {
        m_selectedDb.reset();
        event.Skip();
        return;
    }

    if (!initDatabase(selectedPath))
    {
        m_selectedDb.reset();
        event.Skip();
        return;
    }

    if (!sessionCache.contains(selectedPath))
    {
        CachedFileData newData;
        AcDbObjectId msid = acdbSymUtil()->blockModelSpaceId(m_selectedDb.get());

        if (wxImage modelImage = BlockWorker::getBlockImage(msid, 400, 225, 1.0, { 25, 25, 25 }); modelImage.IsOk())
        {
            newData.modelPreview = wxBitmap(modelImage);
        }
        if (BlockWorker::getBlockInfoFromdDb(m_selectedDb.get(), newData.blockInfo) == eOk)
        {
            sessionCache[selectedPath] = std::move(newData);
        }
        else
        {
            m_selectedDb.reset();
            event.Skip();
            return;
        }
    }

    const auto& data = sessionCache.at(selectedPath);

    if (data.modelPreview.IsOk()) {
        m_staticPreviewCtrl->SetBitmap(data.modelPreview);
    }

    {// free the old wxImageList
        m_listCtrl->DeleteAllItems();
        m_listCtrl->AssignImageList(nullptr, wxIMAGE_LIST_NORMAL);
    }

    if (!data.blockInfo.empty())
    {
        auto* imageList = new wxImageList(64, 64, false, static_cast<int>(data.blockInfo.size()));
        long itemIndex = 0;

        for (const auto& item : data.blockInfo) {
            int imgIdx = -1;
            if (item.preview.IsOk()) {
                imgIdx = imageList->Add(wxBitmap{ item.preview });
            }
            m_listCtrl->InsertItem(itemIndex, item.name, imgIdx);
            itemIndex++;
        }
        m_listCtrl->AssignImageList(imageList, wxIMAGE_LIST_NORMAL);
    }
    event.Skip();
}

void WxBlockPanel::OnListctrlSelected(wxListEvent& event)
{
    event.Skip();
}

void WxBlockPanel::OnListctrlBeginDrag(wxListEvent& event)
{
    CAcModuleResourceOverride rsrc;
    long itemIndex = event.GetIndex();
    if (itemIndex != wxNOT_FOUND)
    {
        COleDataSource source;
        CBlkFileDropTarget dropTarget;

        if (!acedStartOverrideDropTarget(&dropTarget))
            acutPrintf(_T("Error in overriding Custom drop target!\n"));

        DROPEFFECT dwEffect = source.DoDragDrop(DROPEFFECT_NONE | DROPEFFECT_MOVE);

        if (!acedEndOverrideDropTarget(&dropTarget))
            acutPrintf(_T("Error in ending override drop target\n"));

        if (dwEffect)
        {
            wxString blockName = m_listCtrl->GetItemText(itemIndex, 0);

            int osFlags = OnScreenFlags::None;
            SETBIT(osFlags, int(OnScreenFlags::Rotate), isRosChecked());
            SETBIT(osFlags, int(OnScreenFlags::Scale), isSosChecked());

            if (BlockWorker::insertBlockTableRecord(m_selectedDb.get(), blockName, getScaleValue(), getRotationValue(), (OnScreenFlags)osFlags) == eOk)
                acutPrintf(_T("\n"));
            else
                acutPrintf(_T("\nOops, Something went wrong"));
        }
    }
    event.Skip();
}

void WxBlockPanel::NavigateToFolder(const wxString& folder)
{
    CAcModuleResourceOverride rsrc;
    if (!wxDirExists(folder))
    {
        acutPrintf(L"\nNavigateToFolder failed: Path does not exist -> %ls", (const wchar_t*)folder);
        return;
    }
    m_dirCtrl->CollapseTree();
    m_dirCtrl->SelectPath(folder);
    m_dirCtrl->ExpandPath(folder);
}

void WxBlockPanel::OnChoiceRightClick(wxMouseEvent& event)
{
    CAcModuleResourceOverride rsrc;

    if (!m_choiceCtrl || m_choiceCtrl->IsEmpty())
        return;

    enum MenuIds
    {
        ID_MENU_REMOVE_CURRENT = wxID_HIGHEST + 10,
        ID_MENU_CLEAR_FAVORITES
    };

    int sel = m_choiceCtrl->GetSelection();

    wxMenu menu;
    if (sel != wxNOT_FOUND)
    {
        menu.Append(ID_MENU_REMOVE_CURRENT, L"Remove current favorite");
        menu.AppendSeparator();
    }
    menu.Append(ID_MENU_CLEAR_FAVORITES, L"Clear all favorites");

    // Prevent wxMenuEvent from bubbling up to a null top-level parent in BricsCAD
    auto swallowMenuEvent = [](wxMenuEvent& e) { /* do not call e.Skip() */ };
    menu.Bind(wxEVT_MENU_OPEN, swallowMenuEvent);
    menu.Bind(wxEVT_MENU_CLOSE, swallowMenuEvent);
    menu.Bind(wxEVT_MENU_HIGHLIGHT, swallowMenuEvent);

    menu.Bind(wxEVT_MENU, [this, sel](wxCommandEvent& cmdEvent)
        {
            switch (cmdEvent.GetId())
            {
                case ID_MENU_REMOVE_CURRENT:
                {
                    if (sel != wxNOT_FOUND && sel < (int)m_choiceCtrl->GetCount())
                    {
                        m_choiceCtrl->Delete(sel);

                        if (m_choiceCtrl->IsEmpty())
                        {
                            wxRegConfig config(wxT("Blockman"), wxT("CADExt"));
                            config.DeleteEntry(wxT("/Settings/FavoritesCount"));
                            config.DeleteEntry(wxT("/Settings/ActiveFavorite"));
                            config.DeleteGroup(wxT("/Settings"));
                            config.Flush();
                        }
                        else
                        {
                            // Select the item that took its place, or the last item if we deleted the end
                            int nextSel = std::min(sel, (int)m_choiceCtrl->GetCount() - 1);
                            m_choiceCtrl->SetSelection(nextSel);
                            NavigateToFolder(m_choiceCtrl->GetString(nextSel));
                            SaveChoiceSetting();
                        }
                    }
                    break;
                }
                case ID_MENU_CLEAR_FAVORITES:
                {
                    int response = wxMessageBox(
                        L"Are you sure you want to clear all favorite folders?",
                        L"Clear Favorites",
                        wxYES_NO | wxICON_QUESTION,
                        this
                    );

                    if (response == wxYES)
                    {
                        m_choiceCtrl->Clear();

                        wxRegConfig config(wxT("Blockman"), wxT("CADExt"));
                        config.DeleteEntry(wxT("/Settings/FavoritesCount"));
                        config.DeleteEntry(wxT("/Settings/ActiveFavorite"));
                        config.DeleteGroup(wxT("/Settings"));
                        config.Flush();
                    }
                    break;
                }
            }
        });

    m_choiceCtrl->PopupMenu(&menu, event.GetPosition());
}

void WxBlockPanel::OnChoiceChanged(wxCommandEvent& event)
{
    CAcModuleResourceOverride rsrc;
    if (wxString activeFolder = event.GetString(); !activeFolder.IsEmpty())
    {
        NavigateToFolder(activeFolder);
    }
    SaveChoiceSetting();
}

void WxBlockPanel::OnListCtrlLeftDClick(wxMouseEvent& event)
{
    CAcModuleResourceOverride rsrc;
    wxPoint pos = event.GetPosition();
    int flags = 0;
    long itemIndex = m_listCtrl->HitTest(pos, flags);
    if (itemIndex != wxNOT_FOUND)
    {
        wxString blockName = m_listCtrl->GetItemText(itemIndex, 0);
        int osFlags = OnScreenFlags::None;
        SETBIT(osFlags, int(OnScreenFlags::Rotate), isRosChecked());
        SETBIT(osFlags, int(OnScreenFlags::Scale), isSosChecked());
        if (BlockWorker::insertBlockTableRecord(m_selectedDb.get(), blockName, getScaleValue(), getRotationValue(), (OnScreenFlags)osFlags) == eOk)
            acutPrintf(_T("\n"));
        else
            acutPrintf(_T("\nOops, Something went wrong"));
    }
    event.Skip();
}

void WxBlockPanel::OnPreviewLeftDClick(wxMouseEvent& event)
{
    CAcModuleResourceOverride rsrc;
    int osFlags = OnScreenFlags::None;
    SETBIT(osFlags, int(OnScreenFlags::Rotate), isRosChecked());
    SETBIT(osFlags, int(OnScreenFlags::Scale), isSosChecked());
    if (BlockWorker::insertDwg(m_selectedDb.get(), getScaleValue(), getRotationValue(), (OnScreenFlags)osFlags) == eOk)
        acutPrintf(_T("\n"));
    else
        acutPrintf(_T("\nOops, Something went wrong"));
    event.Skip();
}

void WxBlockPanel::OnDirCtrlRightClick(wxTreeEvent& event)
{
    CAcModuleResourceOverride rsrc;

    wxTreeItemId itemId = event.GetItem();
    if (!itemId.IsOk())
        return;

    // Select the right-clicked item so the visual selection matches the menu
    m_dirCtrl->GetTreeCtrl()->SelectItem(itemId);
    wxString path = m_dirCtrl->GetPath(itemId);
    if (path.IsEmpty())
        return;

    bool isDir = wxFileName::DirExists(path);
    bool isDwg = !isDir && path.Lower().EndsWith(".dwg");

    // Ignore non-folder, non-.dwg files (remove this check if you still want "Open folder in Explorer" for other files)
    if (!isDir && !isDwg)
        return;

    enum MenuIds
    {
        ID_MENU_ADD_FAVORITE = wxID_HIGHEST + 1,
        ID_MENU_OPEN_IN_CAD,
        ID_MENU_OPEN_EXPLORER
    };

    wxMenu menu;

    if (isDir)
    {
        wxFileName dirName = wxFileName::DirName(path);
        wxString folderName = dirName.GetDirs().IsEmpty() ? dirName.GetVolume() : dirName.GetDirs().Last();

        menu.Append(ID_MENU_ADD_FAVORITE, wxString::Format(L"Add \"%s\" folder to favorites", folderName));
        menu.Append(ID_MENU_OPEN_EXPLORER, L"Open folder in Explorer");
    }
    else if (isDwg)
    {
        menu.Append(ID_MENU_OPEN_IN_CAD, L"Open in CAD");
        menu.Append(ID_MENU_OPEN_EXPLORER, L"Open folder in Explorer");
    }

    // Prevent wxMenuEvent from bubbling up to a null top-level parent in BricsCAD
    auto swallowMenuEvent = [](wxMenuEvent& e) { /* do not call e.Skip() */ };
    menu.Bind(wxEVT_MENU_OPEN, swallowMenuEvent);
    menu.Bind(wxEVT_MENU_CLOSE, swallowMenuEvent);
    menu.Bind(wxEVT_MENU_HIGHLIGHT, swallowMenuEvent);

    // Handle menu selections
    menu.Bind(wxEVT_MENU, [this, path, isDir](wxCommandEvent& cmdEvent)
        {
            switch (cmdEvent.GetId())
            {
                case ID_MENU_ADD_FAVORITE:
                {
                    if (int existingIndex = m_choiceCtrl->FindString(path); existingIndex == wxNOT_FOUND)
                    {
                        int newIndex = m_choiceCtrl->Append(path);
                        m_choiceCtrl->SetSelection(newIndex);
                    }
                    else
                    {
                        m_choiceCtrl->SetSelection(existingIndex);
                    }
                    NavigateToFolder(path);
                    SaveChoiceSetting();
                    break;
                }
                case ID_MENU_OPEN_IN_CAD:
                {
                    m_selectedDb.reset();
                    if (acDocManagerPtr()->isApplicationContext())
                        acDocManagerPtr()->appContextOpenDocument(path.t_str());
                    else
                        acutPrintf(_T("\n[Error] Failed to acquire main Application Context.\n"));
                    break;
                }
                case ID_MENU_OPEN_EXPLORER:
                {
                    if (isDir)
                        wxExecute(wxString::Format(L"explorer.exe \"%s\"", path));
                    else
                        wxExecute(wxString::Format(L"explorer.exe /select,\"%s\"", path));
                    break;
                }
            }
        });

    m_dirCtrl->GetTreeCtrl()->PopupMenu(&menu, event.GetPoint());
}

void WxBlockPanel::SaveChoiceSetting()
{
    CAcModuleResourceOverride rsrc;
    if (!m_choiceCtrl)
        return;

    wxRegConfig config(wxT("Blockman"), wxT("CADExt"));

    int itemCount = m_choiceCtrl->GetCount();
    config.Write(wxT("/Settings/FavoritesCount"), itemCount);

    for (int i = 0; i < itemCount; ++i)
    {
        wxString key = wxString::Format(wxT("/Settings/FavoriteFolder_%d"), i);
        config.Write(key, m_choiceCtrl->GetString(i));
    }
    if (int selectionIndex = m_choiceCtrl->GetSelection(); selectionIndex != wxNOT_FOUND)
    {
        config.Write(wxT("/Settings/ActiveFavorite"), m_choiceCtrl->GetString(selectionIndex));
    }
    else
    {
        config.Write(wxT("/Settings/ActiveFavorite"), wxEmptyString);
    }

    config.Flush(); // Commits into HKEY_CURRENT_USER\Software\CADExt\Blockman
}

void WxBlockPanel::LoadChoiceSetting()
{
    CAcModuleResourceOverride rsrc;
    if (!m_choiceCtrl)
        return;

    m_choiceCtrl->Clear();
    wxRegConfig config(wxT("Blockman"), wxT("CADExt"));
    int itemCount = config.ReadLong(wxT("/Settings/FavoritesCount"), 0);

    for (int i = 0; i < itemCount; ++i)
    {
        wxString key = wxString::Format(wxT("/Settings/FavoriteFolder_%d"), i);
        wxString folderPath = config.Read(key, wxEmptyString);

        if (!folderPath.IsEmpty() && wxDirExists(folderPath))
        {
            m_choiceCtrl->Append(folderPath);
        }
    }

    if (wxString activeFolder = config.Read(wxT("/Settings/ActiveFavorite"), wxEmptyString); !activeFolder.IsEmpty())
    {
        int index = m_choiceCtrl->FindString(activeFolder);
        if (index != wxNOT_FOUND)
        {
            m_choiceCtrl->SetSelection(index);
            NavigateToFolder(activeFolder);
        }
    }
}

double WxBlockPanel::getScaleValue() const
{
    CAcModuleResourceOverride rsrc;
    double scale = 1.0;
    auto str = m_scaleTextCtrl->GetValue();
    if (!str.ToDouble(&scale) || std::fabs(scale) < 1e-9)
    {
        acutPrintf(L"\nConversion failed or scale is zero: defaulting to 1.0 -> getScaleValue");
        return 1.0;
    }
    return scale;
}

double WxBlockPanel::getRotationValue() const
{
    CAcModuleResourceOverride rsrc;
    double deg = 0.0;
    auto str = m_rotationTextCtrl->GetValue();
    if (!str.ToDouble(&deg))
    {
        acutPrintf(L"\nConversion failed: -> getRotationValue");
        return 0.0;
    }
    return deg * (M_PI / 180.0);
}

bool WxBlockPanel::isRosChecked() const
{
    return m_rosCheckBoxCtrl && m_rosCheckBoxCtrl->IsChecked();
}

bool WxBlockPanel::isSosChecked() const
{
    return m_sosCheckBoxCtrl && m_sosCheckBoxCtrl->IsChecked();
}

BEGIN_MESSAGE_MAP(WxBlockPanelMFC, BcUiPanelMFC)
    ON_WM_DESTROY()
END_MESSAGE_MAP()

//---------------------------------------------------------------------
// WxBlockPanelMFC
WxBlockPanelMFC::WxBlockPanelMFC()
    : BcUiPanelMFC(ACRX_T("BockPanel"), ACRX_T("WxBlockPanel"))
{
}

BOOL WxBlockPanelMFC::CreateControlBar(LPCREATESTRUCT lpCreateStruct)
{
    CAcModuleResourceOverride rsrc;
    if (!BcUiPanelMFC::CreateControlBar(lpCreateStruct))
        return FALSE;
    m_thisWin = new wxPanel();
    m_thisWin->SetHWND(this->m_hWnd);
    m_thisWin->AdoptAttributesFromHWND();
    m_blkPanel = new WxBlockPanel(m_thisWin);
    return TRUE;
}

void WxBlockPanelMFC::OnSizeChanged(int cx, int cy)
{
    CAcModuleResourceOverride rsrc;
    BcUiPanelMFC::OnSizeChanged(cx, cy);
    CRect rcClient;
    GetClientRect(&rcClient);
    wxRect wxR(rcClient.left, rcClient.top, rcClient.Width(), rcClient.Height());
    m_blkPanel->SetSize(wxR);
}

void WxBlockPanelMFC::OnDestroy()
{
    m_blkPanel->Uninit();
    CWnd::OnDestroy();
}
