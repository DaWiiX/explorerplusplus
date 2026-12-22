// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#pragma once

#include "MouseEvent.h"

// Allows the AddressBarView controller to be notified of events that occur within the view.
class AddressBarViewDelegate
{
public:
	virtual ~AddressBarViewDelegate() = default;

	// Called when a key is pressed while the edit control has focus. Returning true indicates
	// that the key was handled.
	virtual bool OnKeyPressed(UINT key) = 0;

	virtual void OnBeginDrag() = 0;
	virtual void OnFocused() = 0;

	// Called when a segment within the breadcrumb bar is clicked. The segment index refers to
	// the segment within the full set of segments.
	virtual void OnBreadcrumbSegmentClicked(size_t segmentIndex, const MouseEvent &event) = 0;

	// Called when the chevron for a segment within the breadcrumb bar is clicked. The point is
	// in screen coordinates and indicates where the associated menu should be shown.
	virtual void OnBreadcrumbSegmentChevronClicked(size_t segmentIndex, const POINT &ptScreen) = 0;

	// Called when the overflow chevron within the breadcrumb bar is clicked. The point is in
	// screen coordinates and indicates where the associated menu should be shown.
	virtual void OnBreadcrumbOverflowChevronClicked(const POINT &ptScreen) = 0;

	// Called when an area of the breadcrumb bar that doesn't contain a segment or chevron is
	// clicked.
	virtual void OnBreadcrumbEmptyAreaClicked() = 0;
};
