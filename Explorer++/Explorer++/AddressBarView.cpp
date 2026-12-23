// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "stdafx.h"
#include "AddressBarView.h"
#include "AddressBarViewDelegate.h"
#include "BreadcrumbBarView.h"
#include "BreadcrumbBarViewDelegate.h"
#include "MouseEvent.h"
#include "TestHelper.h"
#include "../Helper/DpiCompatibility.h"
#include "../Helper/WindowHelper.h"
#include "../Helper/WindowSubclass.h"
#include <Shlwapi.h>

AddressBarView::AddressBarView(ViewBase *parent, const Config *config,
	const ThemeManager *themeManager) :
	ViewBase(CreateAddressBar(parent)),
	m_comboBoxEx(CreateComboBoxEx(GetHWND())),
	m_fontSetter(m_comboBoxEx, config)
{
	HIMAGELIST smallIcons;
	BOOL res = Shell_GetImageLists(nullptr, &smallIcons);
	CHECK(res);
	SendMessage(m_comboBoxEx, CBEM_SETIMAGELIST, 0, reinterpret_cast<LPARAM>(smallIcons));

	AddSubclass(std::make_unique<WindowSubclass>(m_comboBoxEx,
		std::bind_front(&AddressBarView::ComboBoxExSubclass, this)));

	auto edit = GetEditControl();
	AddSubclass(std::make_unique<WindowSubclass>(edit,
		std::bind_front(&AddressBarView::EditSubclass, this)));

	HRESULT hr = SHAutoComplete(edit, SHACF_FILESYSTEM | SHACF_AUTOSUGGEST_FORCE_ON);
	DCHECK(SUCCEEDED(hr));

	AddSubclass(std::make_unique<WindowSubclass>(GetHWND(),
		std::bind_front(&AddressBarView::ContainerSubclass, this)));

	AddSubclass(std::make_unique<WindowSubclass>(parent->GetHWND(),
		std::bind_front(&AddressBarView::ParentSubclass, this)));

	m_breadcrumbBarView = std::make_unique<BreadcrumbBarView>(this, config, themeManager);
	m_breadcrumbBarView->SetDelegate(this);

	// The height required by the breadcrumb bar depends on its font, which is updated
	// separately from the font used by the edit control. Notifying here ensures the band
	// is resized once both views have been updated.
	m_breadcrumbBarView->AddSizeRequirementsChangedObserver(
		[this]() { NotifySizeRequirementsChanged(); });

	m_fontSetter.fontUpdatedSignal.AddObserver(
		std::bind(&AddressBarView::OnFontOrDpiUpdated, this));

	// The breadcrumb bar is shown by default. The edit control is only shown while the address
	// bar is in edit mode.
	ShowWindow(m_comboBoxEx, SW_HIDE);

	UpdateChildLayout();
}

HWND AddressBarView::CreateAddressBar(ViewBase *parent)
{
	// Note that a non 0 height needs to be passed in here, so that the band has the same minimum
	// height as it did when the combo box was inserted into the rebar directly.
	HWND hwnd = CreateWindowEx(WS_EX_TOOLWINDOW, L"STATIC", L"",
		WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 200,
		parent->GetHWND(), nullptr, GetModuleHandle(nullptr), nullptr);
	CHECK(hwnd);

	return hwnd;
}

HWND AddressBarView::CreateComboBoxEx(HWND parent)
{
	// Note that a non 0 height needs to be passed in here. That's because the control will
	// interpret the height as the combined height of the edit control plus dropdown (see
	// https://devblogs.microsoft.com/oldnewthing/20060310-17/?p=31973).
	//
	// If the height is 0, the edit control will still display normally, but the dropdown will
	// seemingly never appear, since its height will be 0.
	HWND hwnd = CreateWindowEx(WS_EX_TOOLWINDOW, WC_COMBOBOXEX, L"",
		WS_CHILD | WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
		0, 0, 0, 200, parent, nullptr, GetModuleHandle(nullptr), nullptr);
	CHECK(hwnd);

	return hwnd;
}

LRESULT AddressBarView::ContainerSubclass(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_ERASEBKGND:
		// One of the two child views will always cover the entire client area.
		return 1;

	case WM_SIZE:
		UpdateChildLayout();
		break;

	case WM_DESTROY:
		// The drop targets have to be revoked while the windows they were registered on still
		// exist. Child windows are destroyed after this message has been processed, so revoking
		// here ensures both this window and the combo box are still valid.
		DisableDropTargets();
		break;

	case WM_APP_CHECK_FOCUS:
		if (!IsFocusWithinEditControl())
		{
			ExitEditMode();
		}
		return 0;
	}

	return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT AddressBarView::ComboBoxExSubclass(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_DPICHANGED_AFTERPARENT:
		OnFontOrDpiUpdated();
		break;

	case WM_DESTROY:
		// The combo box can be destroyed without the container being destroyed, so the
		// registration is revoked here as well.
		m_comboBoxDropTargetRegistration.reset();
		break;
	}

	return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT AddressBarView::EditSubclass(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_KEYDOWN:
		if (m_delegate && m_delegate->OnKeyPressed(static_cast<UINT>(wParam)))
		{
			return 0;
		}
		break;

	case WM_SETFOCUS:
		if (m_delegate)
		{
			m_delegate->OnFocused();
		}
		break;

	case WM_KILLFOCUS:
		// Focus can move to the dropdown list that belongs to the combo box, which shouldn't cause
		// the address bar to exit edit mode. The check is deferred, so that the window that ends up
		// with focus can be examined.
		PostMessage(GetHWND(), WM_APP_CHECK_FOCUS, 0, 0);
		break;
	}

	return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT AddressBarView::ParentSubclass(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	switch (uMsg)
	{
	case WM_NOTIFY:
		if (reinterpret_cast<LPNMHDR>(lParam)->hwndFrom == m_comboBoxEx)
		{
			switch (reinterpret_cast<LPNMHDR>(lParam)->code)
			{
			case CBEN_DRAGBEGIN:
				if (m_delegate)
				{
					m_delegate->OnBeginDrag();
				}
				break;
			}
		}
		break;
	}

	return DefSubclassProc(hwnd, uMsg, wParam, lParam);
}

void AddressBarView::SetDelegate(AddressBarViewDelegate *delegate)
{
	m_delegate = delegate;
}

HWND AddressBarView::GetHWND() const
{
	return ViewBase::GetHWND();
}

int AddressBarView::GetHeight() const
{
	// The band needs to be tall enough for both the breadcrumb bar and the edit control, so
	// that switching between the two views does not cause the band to resize.
	int breadcrumbHeight = m_breadcrumbBarView ? m_breadcrumbBarView->GetRequiredHeight() : 0;

	int comboBoxHeight = 0;

	if (m_comboBoxEx)
	{
		RECT rect;

		if (GetWindowRect(m_comboBoxEx, &rect))
		{
			comboBoxHeight = GetRectHeight(&rect);
		}
	}

	return std::max(breadcrumbHeight, comboBoxHeight);
}

void AddressBarView::EnableDropTargets(DropTargetDelegate *dropTargetDelegate)
{
	EnableDropTarget(dropTargetDelegate);

	m_comboBoxDropTargetRegistration =
		std::make_unique<ScopedDropTargetRegistration>(m_comboBoxEx, dropTargetDelegate);
}

void AddressBarView::DisableDropTargets()
{
	DisableDropTarget();
	m_comboBoxDropTargetRegistration.reset();
}

void AddressBarView::Focus()
{
	if (!IsWindowVisible(GetHWND()))
	{
		return;
	}

	EnterEditMode();
}

std::wstring AddressBarView::GetText() const
{
	return GetWindowString(m_comboBoxEx);
}

bool AddressBarView::IsTextModified() const
{
	return SendMessage(GetEditControl(), EM_GETMODIFY, 0, 0);
}

void AddressBarView::SelectAllText()
{
	SendMessage(GetEditControl(), EM_SETSEL, 0, -1);
}

AddressBarView::TextSelection AddressBarView::GetSelection() const
{
	TextSelection selection;
	SendMessage(GetEditControl(), EM_GETSEL, reinterpret_cast<WPARAM>(&selection.start),
		reinterpret_cast<LPARAM>(&selection.end));
	return selection;
}

void AddressBarView::UpdateTextAndIcon(const std::optional<std::wstring> &optionalText,
	int iconIndex)
{
	COMBOBOXEXITEM cbItem = {};
	cbItem.mask = CBEIF_IMAGE | CBEIF_SELECTEDIMAGE | CBEIF_INDENT;
	cbItem.iItem = -1;
	cbItem.iImage = iconIndex;
	cbItem.iSelectedImage = iconIndex;
	cbItem.iIndent = 1;

	if (optionalText)
	{
		WI_SetFlag(cbItem.mask, CBEIF_TEXT);
		cbItem.pszText = const_cast<LPWSTR>(optionalText->c_str());

		m_currentText = *optionalText;
	}

	auto res = SendMessage(m_comboBoxEx, CBEM_SETITEM, 0, reinterpret_cast<LPARAM>(&cbItem));
	DCHECK(res);
}

void AddressBarView::SetUserText(const std::wstring &text)
{
	SendMessage(m_comboBoxEx, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text.c_str()));
	SendMessage(GetEditControl(), EM_SETMODIFY, true, 0);
}

void AddressBarView::RevertText()
{
	SendMessage(m_comboBoxEx, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(m_currentText.c_str()));
}

void AddressBarView::ShowDropDown()
{
	if (!IsWindowVisible(GetHWND()))
	{
		return;
	}

	EnterEditMode();
	SendMessage(m_comboBoxEx, CB_SHOWDROPDOWN, true, 0);
}

void AddressBarView::UpdateSegments(std::vector<BreadcrumbBarView::Segment> segments)
{
	m_breadcrumbBarView->SetSegments(std::move(segments));
}

const std::vector<BreadcrumbBarView::Segment> &AddressBarView::GetSegments() const
{
	return m_breadcrumbBarView->GetSegments();
}

size_t AddressBarView::GetFirstVisibleSegmentIndex() const
{
	return m_breadcrumbBarView->GetFirstVisibleSegmentIndex();
}

std::optional<size_t> AddressBarView::MaybeGetSegmentIndexAtPoint(const POINT &ptScreen) const
{
	if (m_inEditMode)
	{
		return std::nullopt;
	}

	auto target = m_breadcrumbBarView->MaybeGetHitTarget(ptScreen);

	if (!target)
	{
		return std::nullopt;
	}

	return target->segmentIndex;
}

void AddressBarView::SetDropHighlightSegment(std::optional<size_t> segmentIndex)
{
	if (m_inEditMode)
	{
		return;
	}

	m_breadcrumbBarView->SetDropHighlightSegment(segmentIndex);
}

bool AddressBarView::IsInEditMode() const
{
	return m_inEditMode;
}

void AddressBarView::EnterEditMode()
{
	if (m_inEditMode)
	{
		return;
	}

	m_inEditMode = true;

	m_breadcrumbBarView->Hide();
	ShowWindow(m_comboBoxEx, SW_SHOW);
	UpdateChildLayout();

	// The current path is shown and selected, so that it can be replaced by simply typing a new
	// path.
	SendMessage(m_comboBoxEx, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(m_currentText.c_str()));
	SelectAllText();
	SetFocus(GetEditControl());
}

void AddressBarView::ExitEditMode()
{
	if (!m_inEditMode)
	{
		return;
	}

	m_inEditMode = false;

	ShowWindow(m_comboBoxEx, SW_HIDE);
	m_breadcrumbBarView->Show();
	UpdateChildLayout();
}

void AddressBarView::OnSegmentClicked(size_t segmentIndex, const MouseEvent &event)
{
	if (m_delegate)
	{
		m_delegate->OnBreadcrumbSegmentClicked(segmentIndex, event);
	}
}

void AddressBarView::OnSegmentChevronClicked(size_t segmentIndex, const POINT &ptScreen)
{
	if (m_delegate)
	{
		m_delegate->OnBreadcrumbSegmentChevronClicked(segmentIndex, ptScreen);
	}
}

void AddressBarView::OnOverflowChevronClicked(const POINT &ptScreen)
{
	if (m_delegate)
	{
		m_delegate->OnBreadcrumbOverflowChevronClicked(ptScreen);
	}
}

void AddressBarView::OnEmptyAreaClicked()
{
	if (m_delegate)
	{
		m_delegate->OnBreadcrumbEmptyAreaClicked();
	}
}

void AddressBarView::OnEscapePressed()
{
	if (m_delegate)
	{
		m_delegate->OnKeyPressed(VK_ESCAPE);
	}
}

void AddressBarView::OnFocused()
{
	if (m_delegate)
	{
		m_delegate->OnFocused();
	}
}

HWND AddressBarView::GetEditControl() const
{
	return reinterpret_cast<HWND>(SendMessage(m_comboBoxEx, CBEM_GETEDITCONTROL, 0, 0));
}

void AddressBarView::OnFontOrDpiUpdated()
{
	UpdateChildLayout();
	NotifySizeRequirementsChanged();
}

void AddressBarView::UpdateChildLayout()
{
	RECT clientRect = {};
	GetClientRect(GetHWND(), &clientRect);

	int width = GetRectWidth(&clientRect);
	int height = GetRectHeight(&clientRect);

	if (m_comboBoxEx)
	{
		// The height of the combo box is deliberately left unchanged. The height the control
		// was created with determines the height of its dropdown, so resizing it to the height
		// of this view would prevent the dropdown from being displayed.
		RECT comboBoxRect;
		int comboBoxHeight = GetWindowRect(m_comboBoxEx, &comboBoxRect)
			? GetRectHeight(&comboBoxRect)
			: height;

		SetWindowPos(m_comboBoxEx, nullptr, 0, 0, width, comboBoxHeight,
			SWP_NOZORDER | SWP_NOACTIVATE);
	}

	if (m_breadcrumbBarView)
	{
		SetWindowPos(m_breadcrumbBarView->GetHWND(), nullptr, 0, 0, width, height,
			SWP_NOZORDER | SWP_NOACTIVATE);
	}
}

bool AddressBarView::IsFocusWithinEditControl() const
{
	auto focus = GetFocus();

	if (!focus || !m_comboBoxEx)
	{
		return false;
	}

	if (focus == m_comboBoxEx || IsChild(m_comboBoxEx, focus))
	{
		return true;
	}

	// The dropdown list may be owned by the combo box, rather than being one of its children.
	for (auto window = focus; window; window = GetWindow(window, GW_OWNER))
	{
		if (window == m_comboBoxEx)
		{
			return true;
		}
	}

	return false;
}

AddressBarViewDelegate *AddressBarView::GetDelegateForTesting()
{
	CHECK(IsInTest());
	return m_delegate;
}

void AddressBarView::SetTextForTesting(const std::wstring &text)
{
	CHECK(IsInTest());
	SendMessage(m_comboBoxEx, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text.c_str()));
	SendMessage(GetEditControl(), EM_SETMODIFY, TRUE, 0);
}
