// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "pch.h"
#include "BreadcrumbBarView.h"
#include "BreadcrumbBarViewDelegate.h"
#include "BrowserTestBase.h"
#include "BrowserWindowFake.h"
#include "MouseEvent.h"
#include <gtest/gtest.h>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace testing;

namespace
{

class BreadcrumbBarViewDelegateFake : public BreadcrumbBarViewDelegate
{
public:
	void OnSegmentClicked(size_t segmentIndex, const MouseEvent &event) override
	{
		UNREFERENCED_PARAMETER(event);

		m_segmentClickCount++;
		m_clickedSegment = segmentIndex;
	}

	void OnSegmentChevronClicked(size_t segmentIndex, const POINT &ptScreen) override
	{
		UNREFERENCED_PARAMETER(ptScreen);

		m_segmentChevronClickCount++;
		m_clickedChevronSegment = segmentIndex;
	}

	void OnOverflowChevronClicked(const POINT &ptScreen) override
	{
		UNREFERENCED_PARAMETER(ptScreen);

		m_overflowChevronClickCount++;
	}

	void OnEmptyAreaClicked() override
	{
		m_emptyAreaClickCount++;
	}

	void OnEscapePressed() override
	{
		m_escapePressedCount++;
	}

	void OnFocused() override
	{
		m_focusedCount++;
	}

	int m_segmentClickCount = 0;
	std::optional<size_t> m_clickedSegment;
	int m_segmentChevronClickCount = 0;
	std::optional<size_t> m_clickedChevronSegment;
	int m_overflowChevronClickCount = 0;
	int m_emptyAreaClickCount = 0;
	int m_escapePressedCount = 0;
	int m_focusedCount = 0;
};

}

class BreadcrumbBarViewTest : public BrowserTestBase
{
protected:
	BreadcrumbBarViewTest() :
		m_browser(AddBrowser()),
		m_view(std::make_unique<BreadcrumbBarView>(m_browser->GetView(), &m_config,
			&m_themeManager))
	{
		m_view->SetDelegate(&m_delegate);
	}

	void SetViewSize(int width, int height)
	{
		SetWindowPos(m_view->GetHWND(), nullptr, 0, 0, width, height,
			SWP_NOZORDER | SWP_NOACTIVATE);
	}

	static std::vector<BreadcrumbBarView::Segment> CreateSegments(
		std::initializer_list<std::wstring> names)
	{
		std::vector<BreadcrumbBarView::Segment> segments;

		for (const auto &name : names)
		{
			segments.push_back({ name, 0 });
		}

		return segments;
	}

	static POINT GetCenter(const RECT &rect)
	{
		return { (rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2 };
	}

	// Returns a point that's within the text portion of the given segment.
	static POINT GetTextPoint(const RECT &segmentRect)
	{
		return { segmentRect.left + 1, (segmentRect.top + segmentRect.bottom) / 2 };
	}

	void ClickAt(const POINT &ptClient)
	{
		SendMessage(m_view->GetHWND(), WM_LBUTTONDOWN, 0, MAKELPARAM(ptClient.x, ptClient.y));
		SendMessage(m_view->GetHWND(), WM_LBUTTONUP, 0, MAKELPARAM(ptClient.x, ptClient.y));
	}

	BrowserWindowFake *const m_browser;
	std::unique_ptr<BreadcrumbBarView> m_view;
	BreadcrumbBarViewDelegateFake m_delegate;
};

TEST_F(BreadcrumbBarViewTest, AllSegmentsVisibleWhenWide)
{
	SetViewSize(1000, 30);
	m_view->SetSegments(CreateSegments({ L"c:", L"folder1", L"folder2" }));

	EXPECT_EQ(m_view->GetSegments().size(), 3u);
	EXPECT_EQ(m_view->GetFirstVisibleSegmentIndex(), 0u);
	EXPECT_FALSE(m_view->MaybeGetOverflowChevronRectForTesting());

	for (size_t i = 0; i < 3; i++)
	{
		auto segmentRect = m_view->MaybeGetSegmentRectForTesting(i);
		ASSERT_TRUE(segmentRect);

		if (i > 0)
		{
			auto previousSegmentRect = m_view->MaybeGetSegmentRectForTesting(i - 1);
			ASSERT_TRUE(previousSegmentRect);
			EXPECT_GE(segmentRect->left, previousSegmentRect->right);
		}
	}
}

TEST_F(BreadcrumbBarViewTest, LeadingSegmentsHiddenWhenNarrow)
{
	SetViewSize(80, 30);
	m_view->SetSegments(CreateSegments({ L"c:", L"folder1", L"folder2", L"folder3" }));

	EXPECT_GT(m_view->GetFirstVisibleSegmentIndex(), 0u);
	EXPECT_TRUE(m_view->MaybeGetOverflowChevronRectForTesting());

	// The last segment is always shown, even when there isn't enough space to display it in full.
	EXPECT_TRUE(m_view->MaybeGetSegmentRectForTesting(3));
	EXPECT_FALSE(m_view->MaybeGetSegmentRectForTesting(0));
}

TEST_F(BreadcrumbBarViewTest, HitTesting)
{
	SetViewSize(1000, 30);
	m_view->SetSegments(CreateSegments({ L"c:", L"folder1" }));

	auto segmentRect = m_view->MaybeGetSegmentRectForTesting(1);
	ASSERT_TRUE(segmentRect);
	auto chevronRect = m_view->MaybeGetSegmentChevronRectForTesting(1);
	ASSERT_TRUE(chevronRect);

	POINT textPoint = GetTextPoint(*segmentRect);
	ASSERT_TRUE(ClientToScreen(m_view->GetHWND(), &textPoint));
	auto textTarget = m_view->MaybeGetHitTarget(textPoint);
	ASSERT_TRUE(textTarget);
	EXPECT_EQ(textTarget->type, BreadcrumbBarView::HitTargetType::Segment);
	ASSERT_TRUE(textTarget->segmentIndex);
	EXPECT_EQ(*textTarget->segmentIndex, 1u);

	POINT chevronPoint = GetCenter(*chevronRect);
	ASSERT_TRUE(ClientToScreen(m_view->GetHWND(), &chevronPoint));
	auto chevronTarget = m_view->MaybeGetHitTarget(chevronPoint);
	ASSERT_TRUE(chevronTarget);
	EXPECT_EQ(chevronTarget->type, BreadcrumbBarView::HitTargetType::SegmentChevron);
	ASSERT_TRUE(chevronTarget->segmentIndex);
	EXPECT_EQ(*chevronTarget->segmentIndex, 1u);

	RECT clientRect = {};
	ASSERT_TRUE(GetClientRect(m_view->GetHWND(), &clientRect));
	POINT emptyPoint = { clientRect.right - 2, (clientRect.top + clientRect.bottom) / 2 };
	ASSERT_TRUE(ClientToScreen(m_view->GetHWND(), &emptyPoint));
	EXPECT_FALSE(m_view->MaybeGetHitTarget(emptyPoint));
}

TEST_F(BreadcrumbBarViewTest, ClickSegment)
{
	SetViewSize(1000, 30);
	m_view->SetSegments(CreateSegments({ L"c:", L"folder1" }));

	auto segmentRect = m_view->MaybeGetSegmentRectForTesting(1);
	ASSERT_TRUE(segmentRect);

	ClickAt(GetTextPoint(*segmentRect));

	EXPECT_EQ(m_delegate.m_segmentClickCount, 1);
	ASSERT_TRUE(m_delegate.m_clickedSegment);
	EXPECT_EQ(*m_delegate.m_clickedSegment, 1u);
}

TEST_F(BreadcrumbBarViewTest, ClickSegmentChevron)
{
	SetViewSize(1000, 30);
	m_view->SetSegments(CreateSegments({ L"c:", L"folder1" }));

	auto chevronRect = m_view->MaybeGetSegmentChevronRectForTesting(0);
	ASSERT_TRUE(chevronRect);

	ClickAt(GetCenter(*chevronRect));

	EXPECT_EQ(m_delegate.m_segmentChevronClickCount, 1);
	ASSERT_TRUE(m_delegate.m_clickedChevronSegment);
	EXPECT_EQ(*m_delegate.m_clickedChevronSegment, 0u);
}

TEST_F(BreadcrumbBarViewTest, ClickOverflowChevron)
{
	SetViewSize(80, 30);
	m_view->SetSegments(CreateSegments({ L"c:", L"folder1", L"folder2", L"folder3" }));

	auto overflowChevronRect = m_view->MaybeGetOverflowChevronRectForTesting();
	ASSERT_TRUE(overflowChevronRect);

	ClickAt(GetCenter(*overflowChevronRect));

	EXPECT_EQ(m_delegate.m_overflowChevronClickCount, 1);
}

TEST_F(BreadcrumbBarViewTest, ClickEmptyArea)
{
	SetViewSize(1000, 30);
	m_view->SetSegments(CreateSegments({ L"c:" }));

	RECT clientRect = {};
	ASSERT_TRUE(GetClientRect(m_view->GetHWND(), &clientRect));

	ClickAt({ clientRect.right - 2, (clientRect.top + clientRect.bottom) / 2 });

	EXPECT_EQ(m_delegate.m_emptyAreaClickCount, 1);
}

TEST_F(BreadcrumbBarViewTest, KeyboardNavigation)
{
	SetViewSize(1000, 30);
	m_view->SetSegments(CreateSegments({ L"c:", L"folder1", L"folder2" }));

	SendMessage(m_view->GetHWND(), WM_KEYDOWN, VK_END, 0);
	SendMessage(m_view->GetHWND(), WM_KEYDOWN, VK_RETURN, 0);

	ASSERT_TRUE(m_delegate.m_clickedSegment);
	EXPECT_EQ(*m_delegate.m_clickedSegment, 2u);

	SendMessage(m_view->GetHWND(), WM_KEYDOWN, VK_ESCAPE, 0);
	EXPECT_EQ(m_delegate.m_escapePressedCount, 1);
}

TEST_F(BreadcrumbBarViewTest, DropHighlightSegment)
{
	SetViewSize(1000, 30);
	m_view->SetSegments(CreateSegments({ L"c:", L"folder1" }));

	m_view->SetDropHighlightSegment(1);
	m_view->SetDropHighlightSegment(std::nullopt);

	// The highlighted segment should still be laid out normally.
	EXPECT_TRUE(m_view->MaybeGetSegmentRectForTesting(1));
}

TEST_F(BreadcrumbBarViewTest, OverflowChevronSpacingMatchesSegmentSeparator)
{
	SetViewSize(250, 30);
	m_view->SetSegments(CreateSegments({ L"c:", L"folder1", L"folder2", L"folder3", L"folder4" }));

	auto overflowChevronRect = m_view->MaybeGetOverflowChevronRectForTesting();
	ASSERT_TRUE(overflowChevronRect);

	auto firstVisibleIndex = m_view->GetFirstVisibleSegmentIndex();
	ASSERT_LT(firstVisibleIndex + 1, m_view->GetSegments().size());

	auto firstVisibleRect = m_view->MaybeGetSegmentRectForTesting(firstVisibleIndex);
	ASSERT_TRUE(firstVisibleRect);
	auto nextRect = m_view->MaybeGetSegmentRectForTesting(firstVisibleIndex + 1);
	ASSERT_TRUE(nextRect);

	// The space between the overflow chevron and the first visible segment should be a single
	// separator, i.e. the same as the space between two adjacent visible segments.
	EXPECT_EQ(firstVisibleRect->left - overflowChevronRect->right,
		nextRect->left - firstVisibleRect->right);
}
