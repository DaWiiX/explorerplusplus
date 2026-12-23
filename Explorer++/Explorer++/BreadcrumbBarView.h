// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#pragma once

#include "MainFontSetter.h"
#include "ViewBase.h"
#include <boost/signals2.hpp>
#include <optional>
#include <string>
#include <vector>

class BreadcrumbBarViewDelegate;
struct Config;
class ThemeManager;

// Displays a path as a series of segments. Each segment represents a location within the path
// and can be clicked to navigate to that location. Each segment also contains a chevron, which
// can be clicked to display the items contained within the corresponding location.
//
// If there isn't enough space to display every segment, the leading segments will be hidden
// behind a single overflow chevron.
class BreadcrumbBarView : public ViewBase
{
public:
	struct Segment
	{
		std::wstring name;
		int iconIndex;
	};

	enum class HitTargetType
	{
		Segment,
		SegmentChevron,
		OverflowChevron
	};

	struct HitTarget
	{
		HitTargetType type;

		// Only set when the type is Segment or SegmentChevron.
		std::optional<size_t> segmentIndex;

		bool operator==(const HitTarget &) const = default;
	};

	BreadcrumbBarView(ViewBase *parent, const Config *config, const ThemeManager *themeManager);

	void SetDelegate(BreadcrumbBarViewDelegate *delegate);

	// Returns the height required to display a single row of segments.
	int GetRequiredHeight() const;

	// Triggered when the size required by this view changes (e.g. when the font or DPI changes).
	boost::signals2::connection AddSizeRequirementsChangedObserver(
		const boost::signals2::signal<void()>::slot_type &observer);

	void SetSegments(std::vector<Segment> segments);
	const std::vector<Segment> &GetSegments() const;

	// Returns the target at the given point, which is specified in screen coordinates. If the
	// point isn't over a segment or chevron, std::nullopt will be returned.
	std::optional<HitTarget> MaybeGetHitTarget(const POINT &ptScreen) const;

	// Returns the index of the first segment that's currently visible. Any segments before this
	// index are hidden behind the overflow chevron.
	size_t GetFirstVisibleSegmentIndex() const;

	// Highlights the specified segment (e.g. while an item is being dragged over it).
	void SetDropHighlightSegment(std::optional<size_t> segmentIndex);

	// The methods below are only used in tests.
	std::optional<RECT> MaybeGetSegmentRectForTesting(size_t segmentIndex) const;
	std::optional<RECT> MaybeGetSegmentChevronRectForTesting(size_t segmentIndex) const;
	std::optional<RECT> MaybeGetOverflowChevronRectForTesting() const;

private:
	struct Metrics
	{
		int iconSize = 0;
		int horizontalPadding = 0;
		int verticalPadding = 0;
		int gap = 0;
		int chevronWidth = 0;
		int chevronHeight = 0;
		int separatorWidth = 0;
		int rowHeight = 0;
	};

	struct SegmentLayout
	{
		size_t segmentIndex = 0;
		RECT separatorRect = {};
		RECT segmentRect = {};
		RECT iconRect = {};
		RECT nameRect = {};
		RECT textRect = {};
		RECT chevronRect = {};
	};

	static HWND CreateBreadcrumbBar(ViewBase *parent);
	static RECT GetCenteredRect(const RECT &rect, int width, int height);

	LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	void OnPaint();
	void OnMouseMove(const POINT &ptClient);
	void OnMouseLeave();
	void OnLeftButtonDown(const POINT &ptClient);
	void OnLeftButtonUp(const POINT &ptClient, WPARAM keyState);
	bool OnKeyDown(UINT key);
	void OnSetFocus();
	void OnKillFocus();
	void OnFontOrDpiUpdated();

	HFONT GetFont() const;
	void UpdateLayout();
	void Invalidate();
	std::optional<HitTarget> MaybeGetHitTargetAtClientPoint(const POINT &ptClient) const;
	POINT GetScreenPointForSegment(size_t segmentIndex) const;
	void DrawChevron(HDC hdc, const RECT &rect, bool pointsDown, COLORREF color) const;

	BreadcrumbBarViewDelegate *m_delegate = nullptr;
	const ThemeManager *const m_themeManager;
	MainFontSetter m_fontSetter;
	HIMAGELIST m_imageList = nullptr;

	std::vector<Segment> m_segments;
	std::vector<SegmentLayout> m_layout;
	std::optional<RECT> m_overflowChevronRect;
	size_t m_firstVisibleSegmentIndex = 0;
	Metrics m_metrics;

	std::optional<HitTarget> m_hoverTarget;
	std::optional<HitTarget> m_pressedTarget;
	std::optional<size_t> m_keyboardFocusedSegment;
	std::optional<size_t> m_dropHighlightSegment;
	bool m_trackingMouseLeave = false;

	boost::signals2::signal<void()> m_sizeRequirementsChangedSignal;
};
