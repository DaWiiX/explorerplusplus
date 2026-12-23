// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#pragma once

#include "BreadcrumbBarView.h"
#include "BreadcrumbBarViewDelegate.h"
#include "MainFontSetter.h"
#include "RebarBandView.h"
#include "ViewBase.h"
#include "../Helper/ScopedDropTargetRegistration.h"
#include <memory>
#include <optional>
#include <string>
#include <vector>

class AddressBarViewDelegate;
class DropTargetDelegate;
struct Config;
class ThemeManager;

// The address bar consists of two views, only one of which is shown at any point in time:
//
// - A breadcrumb bar, which displays the current path as a series of segments.
// - An edit control, which allows a path to be entered.
//
// The breadcrumb bar is shown by default. The edit control is shown when the address bar is
// switched into edit mode (e.g. when the empty area of the breadcrumb bar is clicked).
class AddressBarView :
	public ViewBase,
	public RebarBandView,
	private BreadcrumbBarViewDelegate
{
public:
	struct TextSelection
	{
		DWORD start;
		DWORD end;

		bool operator==(const TextSelection &) const = default;
	};

	AddressBarView(ViewBase *parent, const Config *config, const ThemeManager *themeManager);

	void SetDelegate(AddressBarViewDelegate *delegate);

	// RebarBandView
	HWND GetHWND() const override;
	int GetHeight() const override;

	// Registers the given delegate as a drop target on both this view and the edit control. The
	// edit control is a child of this view and will be the window under the mouse while in edit
	// mode, so both windows need to be registered.
	void EnableDropTargets(DropTargetDelegate *dropTargetDelegate);
	void DisableDropTargets();

	// Switches the address bar into edit mode and focuses the edit control.
	void Focus();

	std::wstring GetText() const;
	bool IsTextModified() const;
	void SelectAllText();
	TextSelection GetSelection() const;
	void UpdateTextAndIcon(const std::optional<std::wstring> &optionalText, int iconIndex);
	void SetUserText(const std::wstring &text);
	void RevertText();
	void ShowDropDown();

	void UpdateSegments(std::vector<BreadcrumbBarView::Segment> segments);
	const std::vector<BreadcrumbBarView::Segment> &GetSegments() const;
	size_t GetFirstVisibleSegmentIndex() const;
	std::optional<size_t> MaybeGetSegmentIndexAtPoint(const POINT &ptScreen) const;
	void SetDropHighlightSegment(std::optional<size_t> segmentIndex);

	bool IsInEditMode() const;
	void EnterEditMode();
	void ExitEditMode();

	AddressBarViewDelegate *GetDelegateForTesting();
	void SetTextForTesting(const std::wstring &text);

private:
	static constexpr UINT WM_APP_CHECK_FOCUS = WM_APP + 1;

	static HWND CreateAddressBar(ViewBase *parent);
	static HWND CreateComboBoxEx(HWND parent);

	// BreadcrumbBarViewDelegate
	void OnSegmentClicked(size_t segmentIndex, const MouseEvent &event) override;
	void OnSegmentChevronClicked(size_t segmentIndex, const POINT &ptScreen) override;
	void OnOverflowChevronClicked(const POINT &ptScreen) override;
	void OnEmptyAreaClicked() override;
	void OnEscapePressed() override;
	void OnFocused() override;

	LRESULT ContainerSubclass(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	LRESULT ComboBoxExSubclass(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	LRESULT EditSubclass(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	LRESULT ParentSubclass(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam);

	HWND GetEditControl() const;
	void OnFontOrDpiUpdated();
	void UpdateChildLayout();
	bool IsFocusWithinEditControl() const;

	AddressBarViewDelegate *m_delegate = nullptr;
	HWND m_comboBoxEx = nullptr;
	MainFontSetter m_fontSetter;
	std::unique_ptr<BreadcrumbBarView> m_breadcrumbBarView;
	std::unique_ptr<ScopedDropTargetRegistration> m_comboBoxDropTargetRegistration;
	std::wstring m_currentText;
	bool m_inEditMode = false;
};
