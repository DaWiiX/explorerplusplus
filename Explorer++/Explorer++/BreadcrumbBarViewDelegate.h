// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#pragma once

#include "MouseEvent.h"

// Allows the BreadcrumbBarView controller to be notified of events that occur within the view.
class BreadcrumbBarViewDelegate
{
public:
	virtual ~BreadcrumbBarViewDelegate() = default;

	// Called when the text portion of a segment is clicked. The segment index refers to the
	// segment within the full set of segments (i.e. it isn't affected by any segments that are
	// currently hidden behind the overflow chevron).
	virtual void OnSegmentClicked(size_t segmentIndex, const MouseEvent &event) = 0;

	// Called when the chevron for a segment is clicked. The point is in screen coordinates and
	// indicates where the associated menu should be shown.
	virtual void OnSegmentChevronClicked(size_t segmentIndex, const POINT &ptScreen) = 0;

	// Called when the overflow chevron is clicked. The point is in screen coordinates and
	// indicates where the associated menu should be shown.
	virtual void OnOverflowChevronClicked(const POINT &ptScreen) = 0;

	// Called when an area of the view that doesn't contain a segment or chevron is clicked.
	virtual void OnEmptyAreaClicked() = 0;

	virtual void OnEscapePressed() = 0;
	virtual void OnFocused() = 0;
};
