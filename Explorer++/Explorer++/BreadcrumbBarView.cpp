// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "stdafx.h"
#include "BreadcrumbBarView.h"
#include "BreadcrumbBarViewDelegate.h"
#include "MouseEvent.h"
#include "TestHelper.h"
#include "ThemeManager.h"
#include "../Helper/DoubleBufferedPaint.h"
#include "../Helper/DpiCompatibility.h"
#include "../Helper/Helper.h"
#include "../Helper/WindowHelper.h"
#include "../Helper/WindowSubclass.h"
#include <CommCtrl.h>
#include <algorithm>
#include <utility>

BreadcrumbBarView::BreadcrumbBarView(ViewBase *parent, const Config *config,
	const ThemeManager *themeManager) :
	ViewBase(CreateBreadcrumbBar(parent)),
	m_themeManager(themeManager),
	m_fontSetter(GetHWND(), config)
{
	HIMAGELIST smallIcons;
	BOOL res = Shell_GetImageLists(nullptr, &smallIcons);
	CHECK(res);
	m_imageList = smallIcons;

	AddSubclass(std::make_unique<WindowSubclass>(GetHWND(),
		std::bind_front(&BreadcrumbBarView::WndProc, this)));

	m_fontSetter.fontUpdatedSignal.AddObserver(
		std::bind(&BreadcrumbBarView::OnFontOrDpiUpdated, this));
}

HWND BreadcrumbBarView::CreateBreadcrumbBar(ViewBase *parent)
{
	HWND hwnd = CreateWindowEx(WS_EX_TOOLWINDOW, L"STATIC", L"",
		WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | SS_NOTIFY, 0, 0, 0, 0,
		parent->GetHWND(), nullptr, GetModuleHandle(nullptr), nullptr);
	CHECK(hwnd);

	return hwnd;
}

void BreadcrumbBarView::SetDelegate(BreadcrumbBarViewDelegate *delegate)
{
	m_delegate = delegate;
}

void BreadcrumbBarView::SetSegments(std::vector<Segment> segments)
{
	m_segments = std::move(segments);

	if (m_keyboardFocusedSegment && *m_keyboardFocusedSegment >= m_segments.size())
	{
		m_keyboardFocusedSegment.reset();
	}

	if (m_dropHighlightSegment && *m_dropHighlightSegment >= m_segments.size())
	{
		m_dropHighlightSegment.reset();
	}

	m_hoverTarget.reset();
	m_pressedTarget.reset();

	UpdateLayout();
	Invalidate();
}

const std::vector<BreadcrumbBarView::Segment> &BreadcrumbBarView::GetSegments() const
{
	return m_segments;
}

std::optional<BreadcrumbBarView::HitTarget> BreadcrumbBarView::MaybeGetHitTarget(
	const POINT &ptScreen) const
{
	POINT ptClient = ptScreen;
	auto res = ScreenToClient(GetHWND(), &ptClient);

	if (!res)
	{
		return std::nullopt;
	}

	return MaybeGetHitTargetAtClientPoint(ptClient);
}

std::optional<BreadcrumbBarView::HitTarget> BreadcrumbBarView::MaybeGetHitTargetAtClientPoint(
	const POINT &ptClient) const
{
	if (m_overflowChevronRect && PtInRect(&*m_overflowChevronRect, ptClient))
	{
		return HitTarget{ HitTargetType::OverflowChevron, std::nullopt };
	}

	for (const auto &layout : m_layout)
	{
		if (PtInRect(&layout.chevronRect, ptClient))
		{
			return HitTarget{ HitTargetType::SegmentChevron, layout.segmentIndex };
		}

		if (PtInRect(&layout.textRect, ptClient))
		{
			return HitTarget{ HitTargetType::Segment, layout.segmentIndex };
		}
	}

	return std::nullopt;
}

size_t BreadcrumbBarView::GetFirstVisibleSegmentIndex() const
{
	return m_firstVisibleSegmentIndex;
}

void BreadcrumbBarView::SetDropHighlightSegment(std::optional<size_t> segmentIndex)
{
	if (m_dropHighlightSegment == segmentIndex)
	{
		return;
	}

	m_dropHighlightSegment = segmentIndex;
	Invalidate();
}

std::optional<RECT> BreadcrumbBarView::MaybeGetSegmentRectForTesting(size_t segmentIndex) const
{
	CHECK(IsInTest());

	for (const auto &layout : m_layout)
	{
		if (layout.segmentIndex == segmentIndex)
		{
			return layout.segmentRect;
		}
	}

	return std::nullopt;
}

std::optional<RECT> BreadcrumbBarView::MaybeGetSegmentChevronRectForTesting(
	size_t segmentIndex) const
{
	CHECK(IsInTest());

	for (const auto &layout : m_layout)
	{
		if (layout.segmentIndex == segmentIndex)
		{
			return layout.chevronRect;
		}
	}

	return std::nullopt;
}

std::optional<RECT> BreadcrumbBarView::MaybeGetOverflowChevronRectForTesting() const
{
	CHECK(IsInTest());

	return m_overflowChevronRect;
}

LRESULT BreadcrumbBarView::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch (msg)
	{
	case WM_ERASEBKGND:
		// The entire client area is painted within WM_PAINT.
		return 1;

	case WM_PAINT:
		OnPaint();
		return 0;

	case WM_SIZE:
	case WM_SETFONT:
		UpdateLayout();
		Invalidate();
		break;

	case WM_DPICHANGED_AFTERPARENT:
		OnFontOrDpiUpdated();
		break;

	case WM_THEMECHANGED:
	case WM_SYSCOLORCHANGE:
		Invalidate();
		break;

	case WM_GETDLGCODE:
		return DLGC_WANTARROWS | DLGC_WANTCHARS;

	case WM_SETFOCUS:
		OnSetFocus();
		break;

	case WM_KILLFOCUS:
		OnKillFocus();
		break;

	case WM_MOUSEMOVE:
		OnMouseMove({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
		break;

	case WM_MOUSELEAVE:
		OnMouseLeave();
		break;

	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK:
		OnLeftButtonDown({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) });
		return 0;

	case WM_LBUTTONUP:
		OnLeftButtonUp({ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) }, wParam);
		return 0;

	case WM_KEYDOWN:
		if (OnKeyDown(static_cast<UINT>(wParam)))
		{
			return 0;
		}
		break;
	}

	return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void BreadcrumbBarView::OnPaint()
{
	// The layout is updated here as well, so that the view always paints the most recent layout,
	// even if a size or font change hasn't been processed yet.
	UpdateLayout();

	DoubleBufferedPaint paint(GetHWND());
	HDC hdc = paint.GetMemoryDC();

	auto *colorProvider = m_themeManager->GetCurrentColorProvider();

	RECT clientRect = {};
	GetClientRect(GetHWND(), &clientRect);
	FillRect(hdc, &clientRect, colorProvider->GetBackgroundBrush());

	HGDIOBJ previousFont = SelectObject(hdc, GetFont());
	SetBkMode(hdc, TRANSPARENT);

	if (m_overflowChevronRect)
	{
		bool isHot = m_hoverTarget && m_hoverTarget->type == HitTargetType::OverflowChevron;

		if (isHot)
		{
			FillRect(hdc, &*m_overflowChevronRect, colorProvider->GetHotItemBackgroundBrush());
		}

		// The horizontal chevrons use the downsized width and rotated height, so that a
		// right-pointing chevron has the same proportions as a down-pointing one.
		auto chevronRect = GetCenteredRect(*m_overflowChevronRect, m_metrics.chevronHeight,
			m_metrics.chevronWidth);
		DrawChevron(hdc, chevronRect, false,
			isHot ? colorProvider->GetTextColor() : colorProvider->GetBackgroundTextColor());
	}

	for (const auto &layout : m_layout)
	{
		if (GetRectWidth(&layout.separatorRect) > 0)
		{
			auto separatorRect = GetCenteredRect(layout.separatorRect, m_metrics.chevronHeight,
				m_metrics.chevronWidth);
			DrawChevron(hdc, separatorRect, false, colorProvider->GetDisabledTextColor());
		}

		bool isDropTarget = m_dropHighlightSegment
			&& *m_dropHighlightSegment == layout.segmentIndex;
		bool isKeyboardFocused = m_keyboardFocusedSegment
			&& *m_keyboardFocusedSegment == layout.segmentIndex;
		bool isHot = m_hoverTarget && m_hoverTarget->segmentIndex
			&& *m_hoverTarget->segmentIndex == layout.segmentIndex;

		if (isDropTarget)
		{
			FillRect(hdc, &layout.segmentRect, colorProvider->GetSelectedItemBackgroundBrush());
		}
		else if (isHot)
		{
			FillRect(hdc, &layout.segmentRect, colorProvider->GetHotItemBackgroundBrush());
		}

		if (isKeyboardFocused)
		{
			DrawFocusRect(hdc, &layout.segmentRect);
		}

		const auto &segment = m_segments[layout.segmentIndex];

		if (m_imageList && segment.iconIndex >= 0)
		{
			ImageList_Draw(m_imageList, segment.iconIndex, hdc, layout.iconRect.left,
				layout.iconRect.top, ILD_TRANSPARENT);
		}

		RECT nameRect = layout.nameRect;
		SetTextColor(hdc, colorProvider->GetTextColor());
		DrawText(hdc, segment.name.c_str(), -1, &nameRect,
			DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

		auto chevronRect = GetCenteredRect(layout.chevronRect, m_metrics.chevronWidth,
			m_metrics.chevronHeight);
		// Keep the segment's drop-down chevron quiet until the segment is active, matching the
		// low-contrast separators in Explorer's address bar without losing its affordance.
		COLORREF chevronColor = (isDropTarget || isKeyboardFocused || isHot)
			? colorProvider->GetTextColor()
			: colorProvider->GetDisabledTextColor();
		DrawChevron(hdc, chevronRect, true, chevronColor);
	}

	SelectObject(hdc, previousFont);
}

void BreadcrumbBarView::OnMouseMove(const POINT &ptClient)
{
	if (!m_trackingMouseLeave)
	{
		TRACKMOUSEEVENT trackMouseEvent = {};
		trackMouseEvent.cbSize = sizeof(trackMouseEvent);
		trackMouseEvent.dwFlags = TME_LEAVE;
		trackMouseEvent.hwndTrack = GetHWND();
		TrackMouseEvent(&trackMouseEvent);

		m_trackingMouseLeave = true;
	}

	auto target = MaybeGetHitTargetAtClientPoint(ptClient);

	if (target != m_hoverTarget)
	{
		m_hoverTarget = target;
		Invalidate();
	}
}

void BreadcrumbBarView::OnMouseLeave()
{
	m_trackingMouseLeave = false;

	if (m_hoverTarget || m_pressedTarget)
	{
		m_hoverTarget.reset();
		m_pressedTarget.reset();
		Invalidate();
	}
}

void BreadcrumbBarView::OnLeftButtonDown(const POINT &ptClient)
{
	SetFocus(GetHWND());

	m_pressedTarget = MaybeGetHitTargetAtClientPoint(ptClient);
	Invalidate();
}

void BreadcrumbBarView::OnLeftButtonUp(const POINT &ptClient, WPARAM keyState)
{
	auto pressedTarget = std::exchange(m_pressedTarget, std::nullopt);
	auto target = MaybeGetHitTargetAtClientPoint(ptClient);
	Invalidate();

	// The click is only handled if the button was released over the same target that it was
	// pressed over. Note that both values can be empty, which indicates a click on an empty area
	// of the view.
	if (target != pressedTarget)
	{
		return;
	}

	if (!m_delegate)
	{
		return;
	}

	POINT ptScreen = ptClient;
	ClientToScreen(GetHWND(), &ptScreen);

	if (!target)
	{
		m_delegate->OnEmptyAreaClicked();
		return;
	}

	switch (target->type)
	{
	case HitTargetType::Segment:
		m_delegate->OnSegmentClicked(*target->segmentIndex,
			MouseEvent(ptScreen, WI_IsFlagSet(keyState, MK_SHIFT),
				WI_IsFlagSet(keyState, MK_CONTROL)));
		break;

	case HitTargetType::SegmentChevron:
		m_delegate->OnSegmentChevronClicked(*target->segmentIndex, ptScreen);
		break;

	case HitTargetType::OverflowChevron:
		m_delegate->OnOverflowChevronClicked(ptScreen);
		break;
	}
}

bool BreadcrumbBarView::OnKeyDown(UINT key)
{
	switch (key)
	{
	case VK_LEFT:
	case VK_RIGHT:
	case VK_HOME:
	case VK_END:
	{
		if (m_segments.empty())
		{
			return false;
		}

		size_t currentIndex = m_keyboardFocusedSegment
			? *m_keyboardFocusedSegment
			: m_firstVisibleSegmentIndex;
		size_t updatedIndex = currentIndex;

		switch (key)
		{
		case VK_LEFT:
			updatedIndex = (currentIndex > m_firstVisibleSegmentIndex) ? currentIndex - 1
				: m_firstVisibleSegmentIndex;
			break;

		case VK_RIGHT:
			updatedIndex = std::min(currentIndex + 1, m_segments.size() - 1);
			break;

		case VK_HOME:
			updatedIndex = m_firstVisibleSegmentIndex;
			break;

		case VK_END:
			updatedIndex = m_segments.size() - 1;
			break;
		}

		m_keyboardFocusedSegment = updatedIndex;
		Invalidate();

		return true;
	}

	case VK_RETURN:
		if (m_keyboardFocusedSegment && *m_keyboardFocusedSegment < m_segments.size()
			&& m_delegate)
		{
			m_delegate->OnSegmentClicked(*m_keyboardFocusedSegment,
				MouseEvent(GetScreenPointForSegment(*m_keyboardFocusedSegment),
					IsKeyDown(VK_SHIFT), IsKeyDown(VK_CONTROL)));

			return true;
		}

		return false;

	case VK_ESCAPE:
		if (m_delegate)
		{
			m_delegate->OnEscapePressed();
		}

		return true;
	}

	return false;
}

void BreadcrumbBarView::OnSetFocus()
{
	if (m_delegate)
	{
		m_delegate->OnFocused();
	}

	Invalidate();
}

void BreadcrumbBarView::OnKillFocus()
{
	if (m_keyboardFocusedSegment)
	{
		m_keyboardFocusedSegment.reset();
		Invalidate();
	}
}

void BreadcrumbBarView::OnFontOrDpiUpdated()
{
	UpdateLayout();
	Invalidate();

	m_sizeRequirementsChangedSignal();
}

int BreadcrumbBarView::GetRequiredHeight() const
{
	// The required height only depends on the font and DPI, so it is calculated here
	// directly, rather than being read from the metrics cached by UpdateLayout(). That
	// ensures a valid value is returned even before the first layout has been performed.
	auto &dpiCompatibility = DpiCompatibility::GetInstance();
	UINT dpi = dpiCompatibility.GetDpiForWindow(GetHWND());

	int iconSize = dpiCompatibility.GetSystemMetricsForDpi(SM_CXSMICON, dpi);
	int verticalPadding = dpiCompatibility.ScaleValue(GetHWND(), 2);

	HDC hdc = GetDC(GetHWND());

	if (!hdc)
	{
		return 0;
	}

	TEXTMETRIC textMetrics = {};
	HGDIOBJ previousFont = SelectObject(hdc, GetFont());
	GetTextMetrics(hdc, &textMetrics);
	SelectObject(hdc, previousFont);
	ReleaseDC(GetHWND(), hdc);

	return std::max(iconSize, static_cast<int>(textMetrics.tmHeight))
		+ (verticalPadding * 2);
}

boost::signals2::connection BreadcrumbBarView::AddSizeRequirementsChangedObserver(
	const boost::signals2::signal<void()>::slot_type &observer)
{
	return m_sizeRequirementsChangedSignal.connect(observer);
}

HFONT BreadcrumbBarView::GetFont() const
{
	auto font = reinterpret_cast<HFONT>(SendMessage(GetHWND(), WM_GETFONT, 0, 0));

	if (!font)
	{
		font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
	}

	return font;
}

RECT BreadcrumbBarView::GetCenteredRect(const RECT &rect, int width, int height)
{
	int rectWidth = GetRectWidth(&rect);
	int rectHeight = GetRectHeight(&rect);

	int left = rect.left + (rectWidth - width) / 2;
	int top = rect.top + (rectHeight - height) / 2;

	return { left, top, left + width, top + height };
}

void BreadcrumbBarView::UpdateLayout()
{
	m_layout.clear();
	m_overflowChevronRect.reset();
	m_firstVisibleSegmentIndex = 0;

	RECT clientRect = {};
	GetClientRect(GetHWND(), &clientRect);
	int availableWidth = GetRectWidth(&clientRect);

	auto &dpiCompatibility = DpiCompatibility::GetInstance();
	UINT dpi = dpiCompatibility.GetDpiForWindow(GetHWND());

	m_metrics = {};
	m_metrics.iconSize = dpiCompatibility.GetSystemMetricsForDpi(SM_CXSMICON, dpi);
	m_metrics.horizontalPadding = dpiCompatibility.ScaleValue(GetHWND(), 4);
	m_metrics.verticalPadding = dpiCompatibility.ScaleValue(GetHWND(), 2);
	m_metrics.gap = dpiCompatibility.ScaleValue(GetHWND(), 4);
	m_metrics.chevronWidth = dpiCompatibility.ScaleValue(GetHWND(), 8);
	m_metrics.chevronHeight = dpiCompatibility.ScaleValue(GetHWND(), 5);
	m_metrics.separatorWidth = dpiCompatibility.ScaleValue(GetHWND(), 12);

	HDC hdc = GetDC(GetHWND());

	if (!hdc)
	{
		return;
	}

	std::vector<int> segmentWidths(m_segments.size(), 0);
	int textHeight = 0;

	{
		HGDIOBJ previousFont = SelectObject(hdc, GetFont());

		TEXTMETRIC textMetrics = {};
		GetTextMetrics(hdc, &textMetrics);
		textHeight = textMetrics.tmHeight;

		for (size_t i = 0; i < m_segments.size(); i++)
		{
			SIZE textSize = {};
			GetTextExtentPoint32(hdc, m_segments[i].name.c_str(),
				static_cast<int>(m_segments[i].name.size()), &textSize);

			segmentWidths[i] = m_metrics.horizontalPadding + m_metrics.iconSize + m_metrics.gap
				+ textSize.cx + m_metrics.gap + m_metrics.chevronWidth
				+ m_metrics.horizontalPadding;
		}

		SelectObject(hdc, previousFont);
	}

	ReleaseDC(GetHWND(), hdc);

	m_metrics.rowHeight = std::max(m_metrics.iconSize, textHeight)
		+ (m_metrics.verticalPadding * 2);

	int overflowChevronWidth = (m_metrics.horizontalPadding * 2) + m_metrics.chevronWidth;

	int totalWidth = m_metrics.horizontalPadding;

	for (size_t i = 0; i < m_segments.size(); i++)
	{
		totalWidth += segmentWidths[i];

		if (i > 0)
		{
			totalWidth += m_metrics.separatorWidth;
		}
	}

	totalWidth += m_metrics.horizontalPadding;

	bool showOverflowChevron = !m_segments.empty() && totalWidth > availableWidth;

	if (showOverflowChevron)
	{
		int usedWidth = m_metrics.horizontalPadding + overflowChevronWidth
			+ m_metrics.separatorWidth + m_metrics.horizontalPadding;
		size_t index = m_segments.size();

		while (index > 0)
		{
			int segmentWidth = segmentWidths[index - 1];

			if (index < m_segments.size())
			{
				segmentWidth += m_metrics.separatorWidth;
			}

			// The last segment is always shown, even if there isn't enough space to display it in
			// full (in which case the name will be clipped).
			if (index < m_segments.size() && (usedWidth + segmentWidth) > availableWidth)
			{
				break;
			}

			usedWidth += segmentWidth;
			index--;
		}

		m_firstVisibleSegmentIndex = index;
	}

	int top = (GetRectHeight(&clientRect) - m_metrics.rowHeight) / 2;

	if (top < 0)
	{
		top = 0;
	}

	int bottom = top + m_metrics.rowHeight;
	int x = m_metrics.horizontalPadding;

	if (showOverflowChevron)
	{
		RECT overflowChevronRect = { x, top, x + overflowChevronWidth, bottom };
		m_overflowChevronRect = overflowChevronRect;

		x = overflowChevronRect.right;
	}

	for (size_t i = m_firstVisibleSegmentIndex; i < m_segments.size(); i++)
	{
		SegmentLayout layout = {};
		layout.segmentIndex = i;

		if (i > m_firstVisibleSegmentIndex || showOverflowChevron)
		{
			layout.separatorRect = { x, top, x + m_metrics.separatorWidth, bottom };
			x += m_metrics.separatorWidth;
		}

		layout.segmentRect = { x, top, x + segmentWidths[i], bottom };

		int iconTop = top + ((m_metrics.rowHeight - m_metrics.iconSize) / 2);
		int iconLeft = x + m_metrics.horizontalPadding;
		layout.iconRect = { iconLeft, iconTop, iconLeft + m_metrics.iconSize,
			iconTop + m_metrics.iconSize };

		int nameLeft = layout.iconRect.right + m_metrics.gap;
		int nameRight = layout.segmentRect.right - m_metrics.horizontalPadding
			- m_metrics.chevronWidth - m_metrics.gap;

		if (nameRight < nameLeft)
		{
			nameRight = nameLeft;
		}

		layout.nameRect = { nameLeft, top, nameRight, bottom };
		layout.textRect = { x, top, nameRight, bottom };
		layout.chevronRect = { nameRight, top, layout.segmentRect.right, bottom };

		m_layout.push_back(layout);

		x = layout.segmentRect.right;
	}
}

POINT BreadcrumbBarView::GetScreenPointForSegment(size_t segmentIndex) const
{
	POINT ptScreen = { 0, 0 };

	for (const auto &layout : m_layout)
	{
		if (layout.segmentIndex == segmentIndex)
		{
			ptScreen = { (layout.segmentRect.left + layout.segmentRect.right) / 2,
				(layout.segmentRect.top + layout.segmentRect.bottom) / 2 };
			break;
		}
	}

	ClientToScreen(GetHWND(), &ptScreen);

	return ptScreen;
}

void BreadcrumbBarView::DrawChevron(HDC hdc, const RECT &rect, bool pointsDown,
	COLORREF color) const
{
	int width = GetRectWidth(&rect);
	int height = GetRectHeight(&rect);

	if (width <= 0 || height <= 0)
	{
		return;
	}

	// The chevrons used to be drawn with a one-pixel GDI pen. GDI geometry lines are not
	// anti-aliased, so these tiny glyphs looked blocky and stair-stepped. Draw them with
	// GDI+ instead, using a DPI-scaled stroke with rounded ends and joins. The stroke is
	// inset by half its width so the anti-aliased pixels stay centered within the layout rect.
	const float strokeWidth = (std::max)(1.0f, m_metrics.chevronHeight * 0.28f);
	const float inset = strokeWidth / 2.0f;
	const float left = rect.left + inset;
	const float right = rect.right - inset;
	const float top = rect.top + inset;
	const float bottom = rect.bottom - inset;
	const float horizontalCenter = (rect.left + rect.right) / 2.0f;
	const float verticalCenter = (rect.top + rect.bottom) / 2.0f;
	
	Gdiplus::Graphics graphics(hdc);
	graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
	graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
	
	Gdiplus::Color gdiplusColor;
	gdiplusColor.SetFromCOLORREF(color);
	Gdiplus::Pen pen(gdiplusColor, strokeWidth);
	pen.SetLineJoin(Gdiplus::LineJoinRound);
	pen.SetStartCap(Gdiplus::LineCapRound);
	pen.SetEndCap(Gdiplus::LineCapRound);
	
	if (pointsDown)
	{
		const Gdiplus::PointF points[] = {
			{ left, top },
			{ horizontalCenter, bottom },
			{ right, top }
		};
		graphics.DrawLines(&pen, points, 3);
	}
	else
	{
		const Gdiplus::PointF points[] = {
			{ left, top },
			{ right, verticalCenter },
			{ left, bottom }
		};
		graphics.DrawLines(&pen, points, 3);
	}
}

void BreadcrumbBarView::Invalidate()
{
	InvalidateRect(GetHWND(), nullptr, FALSE);
}
