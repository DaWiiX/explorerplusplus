// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#include "stdafx.h"
#include "AddressBar.h"
#include "AcceleratorManager.h"
#include "AppServices.h"
#include "BreadcrumbBarView.h"
#include "BrowserWindow.h"
#include "IconFetcher.h"
#include "NavigationHelper.h"
#include "PopupMenuView.h"
#include "ResourceLoader.h"
#include "RuntimeHelper.h"
#include "ShellBrowser/NavigationEvents.h"
#include "ShellBrowser/ShellBrowser.h"
#include "ShellBrowser/ShellBrowserEvents.h"
#include "ShellBrowser/ShellBrowserView.h"
#include "ShellContext.h"
#include "ShellEnumerator.h"
#include "ShellIconLoader.h"
#include "ShellItemFilter.h"
#include "ShellItemsMenu.h"
#include "Tab.h"
#include "TabEvents.h"
#include "TestHelper.h"
#include "../Helper/DragDropHelper.h"
#include "../Helper/Helper.h"
#include "../Helper/ShellHelper.h"
#include <glog/logging.h>
#include <algorithm>

AddressBar::AddressBar(AddressBarView *view, BrowserWindow *browser, TabEvents *tabEvents,
	ShellBrowserEvents *shellBrowserEvents, NavigationEvents *navigationEvents,
	const Runtime *runtime, IconFetcher *iconFetcher, AppServices *appServices) :
	m_view(view),
	m_browser(browser),
	m_runtime(runtime),
	m_iconFetcher(iconFetcher),
	m_shellContext(appServices->GetShellContext()),
	m_shellIconLoader(appServices->GetShellIconLoader()),
	m_resourceLoader(appServices->GetResourceLoader()),
	m_acceleratorManager(appServices->GetAcceleratorManager()),
	m_commandTarget(browser->GetCommandTargetManager(), this),
	m_weakPtrFactory(this)
{
	Initialize(tabEvents, shellBrowserEvents, navigationEvents);
}

void AddressBar::Initialize(TabEvents *tabEvents, ShellBrowserEvents *shellBrowserEvents,
	NavigationEvents *navigationEvents)
{
	m_view->SetDelegate(this);
	m_view->EnableDropTargets(this);

	m_connections.push_back(tabEvents->AddSelectedObserver(
		std::bind_front(&AddressBar::OnTabSelected, this), TabEventScope::ForBrowser(*m_browser)));

	m_connections.push_back(shellBrowserEvents->AddDirectoryPropertiesChangedObserver(
		std::bind_front(&AddressBar::OnDirectoryPropertiesChanged, this),
		ShellBrowserEventScope::ForActiveShellBrowser(*m_browser)));

	m_connections.push_back(navigationEvents->AddCommittedObserver(
		std::bind_front(&AddressBar::OnNavigationCommitted, this),
		NavigationEventScope::ForActiveShellBrowser(*m_browser)));
}

AddressBarView *AddressBar::GetView()
{
	return m_view;
}

const std::vector<PidlAbsolute> &AddressBar::GetSegmentPidlsForTesting() const
{
	CHECK(IsInTest());
	return m_segmentPidls;
}

bool AddressBar::OnKeyPressed(UINT key)
{
	switch (key)
	{
	case VK_RETURN:
		OnEnterPressed();
		return true;

	case VK_ESCAPE:
		OnEscapePressed();
		return true;
	}

	return false;
}

void AddressBar::OnEnterPressed()
{
	std::wstring path = m_view->GetText();

	const auto *shellBrowser = m_browser->GetActiveShellBrowser();
	std::wstring currentDirectory = shellBrowser->GetDirectoryPath();

	// When entering a path in the address bar in Windows Explorer, environment variables will be
	// expanded. The behavior here is designed to match that.
	// Note that this does result in potential ambiguity. '%' is a valid character in a filename.
	// That means, for example, it's valid to have a file or folder called %windir%. In cases like
	// that, entering the text %windir% would be ambiguous - the path could refer either to the
	// file/folder or environment variable. Explorer treats it as an environment variable, which is
	// also the behavior here.
	// Additionally, it appears that Explorer doesn't normalize "." in paths (though ".." is
	// normalized). For example, entering "c:\windows\.\" results in an error. Whereas here, the
	// path is normalized before navigation, meaning entering "c:\windows\.\" will result in a
	// navigation to "c:\windows". That also means that entering the relative path ".\" works as
	// expected.
	auto absolutePath = TransformUserEnteredPathToAbsolutePathAndNormalize(path, currentDirectory,
		EnvVarsExpansion::Expand);

	if (!absolutePath)
	{
		// TODO: Should possibly display an error here (perhaps in the status bar).
		return;
	}

	/* TODO: Could keep text user has entered and only revert if navigation fails. */
	// Whether a file or folder is being opened, the address bar text should be reverted to the
	// original text. If the item being opened is a folder, the text will be updated once the
	// navigation commits.
	// Note that if the above call to TransformUserEnteredPathToAbsolutePathAndNormalize() fails,
	// the text won't be reverted. That gives the user the chance to update the text and try again.
	m_view->RevertText();
	m_view->ExitEditMode();

	m_browser->OpenItem(*absolutePath,
		DetermineOpenDisposition(false, IsKeyDown(VK_CONTROL), IsKeyDown(VK_SHIFT)));
	FocusActiveTab();
}

void AddressBar::OnEscapePressed()
{
	if (m_view->IsTextModified())
	{
		m_view->RevertText();
		m_view->SelectAllText();
	}
	else
	{
		FocusActiveTab();
	}

	m_view->ExitEditMode();
}

void AddressBar::FocusActiveTab()
{
	m_browser->GetActiveShellBrowser()->GetView()->Focus();
}

void AddressBar::OnBeginDrag()
{
	const auto *shellBrowser = m_browser->GetActiveShellBrowser();
	const auto &pidl = shellBrowser->GetDirectory();
	StartDragForShellItems({ pidl.Raw() }, DROPEFFECT_LINK);
}

void AddressBar::OnFocused()
{
	m_commandTarget.TargetFocused();
}

void AddressBar::OnBreadcrumbSegmentClicked(size_t segmentIndex, const MouseEvent &event)
{
	if (segmentIndex >= m_segmentPidls.size())
	{
		return;
	}

	m_browser->OpenItem(m_segmentPidls[segmentIndex].Raw(),
		DetermineOpenDisposition(false, event.ctrlKey, event.shiftKey));
}

void AddressBar::OnBreadcrumbSegmentChevronClicked(size_t segmentIndex, const POINT &ptScreen)
{
	if (segmentIndex >= m_segmentPidls.size())
	{
		return;
	}

	const auto &pidl = m_segmentPidls[segmentIndex];

	std::vector<PidlChild> childPidls;
	HRESULT hr = m_shellContext->GetShellEnumerator()->EnumerateDirectory(pidl.Raw(),
		ShellItemFilter::ItemType::FoldersOnly, ShellItemFilter::HiddenItemPolicy::Exclude, nullptr,
		childPidls, std::stop_token());

	if (FAILED(hr) || childPidls.empty())
	{
		return;
	}

	std::vector<PidlAbsolute> pidls;
	pidls.reserve(childPidls.size());

	for (const auto &childPidl : childPidls)
	{
		pidls.push_back(pidl + childPidl);
	}

	ShowItemsMenu(pidls, ptScreen);
}

void AddressBar::OnBreadcrumbOverflowChevronClicked(const POINT &ptScreen)
{
	size_t firstVisibleSegmentIndex = m_view->GetFirstVisibleSegmentIndex();

	if (firstVisibleSegmentIndex == 0 || firstVisibleSegmentIndex > m_segmentPidls.size())
	{
		return;
	}

	std::vector<PidlAbsolute> pidls(m_segmentPidls.begin(),
		m_segmentPidls.begin() + static_cast<std::ptrdiff_t>(firstVisibleSegmentIndex));

	if (pidls.empty())
	{
		return;
	}

	ShowItemsMenu(pidls, ptScreen);
}

void AddressBar::OnBreadcrumbEmptyAreaClicked()
{
	m_view->EnterEditMode();
}

void AddressBar::ShowItemsMenu(const std::vector<PidlAbsolute> &pidls, const POINT &ptScreen)
{
	PopupMenuView popupMenu(m_view->GetHWND(), m_browser);
	ShellItemsMenu menu(&popupMenu, m_acceleratorManager, pidls, m_browser, m_shellIconLoader,
		m_resourceLoader);
	popupMenu.Show(ptScreen);
}

void AddressBar::OnTabSelected(const Tab &tab, const Tab *optPreviousTab)
{
	UNREFERENCED_PARAMETER(optPreviousTab);

	UpdateTextAndIcon(tab.GetShellBrowser());
}

void AddressBar::OnNavigationCommitted(const NavigationRequest *request)
{
	UpdateTextAndIcon(request->GetShellBrowser());
}

void AddressBar::OnDirectoryPropertiesChanged(const ShellBrowser *shellBrowser)
{
	// Since the directory properties have changed, it's possible that the icon has changed.
	// Therefore, the updated icon should always be retrieved.
	UpdateTextAndIcon(shellBrowser, IconUpdateType::AlwaysFetch);
}

void AddressBar::UpdateTextAndIcon(const ShellBrowser *shellBrowser, IconUpdateType iconUpdateType)
{
	// Resetting this here ensures that any previous icon requests that are still ongoing will be
	// ignored once they complete.
	m_scopedStopSource = std::make_unique<ScopedStopSource>();

	const auto &pidl = shellBrowser->GetDirectory();

	auto cachedIconIndex = m_iconFetcher->MaybeGetCachedIconIndex(pidl.Raw());
	int iconIndex;

	if (cachedIconIndex)
	{
		iconIndex = *cachedIconIndex;
	}
	else
	{
		iconIndex = m_iconFetcher->GetDefaultIconIndex(pidl.Raw());
	}

	if (iconUpdateType == IconUpdateType::AlwaysFetch || !cachedIconIndex)
	{
		RetrieveUpdatedIcon(m_weakPtrFactory.GetWeakPtr(), pidl);
	}

	auto fullPathForDisplay = GetFolderPathForDisplayWithFallback(pidl.Raw());
	m_view->UpdateTextAndIcon(fullPathForDisplay, iconIndex);

	UpdateSegments(shellBrowser);
}

concurrencpp::null_result AddressBar::RetrieveUpdatedIcon(WeakPtr<AddressBar> weakSelf,
	PidlAbsolute pidl)
{
	auto *runtime = weakSelf->m_runtime;
	auto iconFetcher = weakSelf->m_iconFetcher;
	auto stopToken = weakSelf->m_scopedStopSource->GetToken();

	auto iconInfo = co_await iconFetcher->GetIconIndexAsync(pidl.Raw(), stopToken);

	if (!iconInfo)
	{
		co_return;
	}

	co_await ResumeOnUiThread(runtime);

	if (stopToken.stop_requested() || !weakSelf)
	{
		co_return;
	}

	weakSelf->m_view->UpdateTextAndIcon(std::nullopt, iconInfo->iconIndex);
}

void AddressBar::UpdateSegments(const ShellBrowser *shellBrowser)
{
	const auto &pidl = shellBrowser->GetDirectory();

	// The segments are built by repeatedly removing the last item from the current pidl, until
	// the root of the namespace is reached. The resulting list is in reverse order, so it needs
	// to be reversed before being used.
	std::vector<PidlAbsolute> segmentPidls;
	auto currentPidl = pidl;
	segmentPidls.push_back(currentPidl);

	while (currentPidl.RemoveLastItem())
	{
		segmentPidls.push_back(currentPidl);
	}

	std::reverse(segmentPidls.begin(), segmentPidls.end());

	// The names and icons are built in local vectors and only assigned to the members once
	// they are complete. The shell calls below can dispatch messages, which allows a pending
	// icon coroutine to call UpdateViewSegments() while the members are still being filled in.
	// Reading a partially filled vector would index past its end.
	std::vector<std::wstring> segmentNames;
	std::vector<int> segmentIconIndices;
	segmentNames.reserve(segmentPidls.size());
	segmentIconIndices.reserve(segmentPidls.size());

	for (const auto &segmentPidl : segmentPidls)
	{
		segmentNames.push_back(GetDisplayNameWithFallback(segmentPidl.Raw(), SHGDN_NORMAL));

		auto cachedIconIndex = m_iconFetcher->MaybeGetCachedIconIndex(segmentPidl.Raw());
		int iconIndex;

		if (cachedIconIndex)
		{
			iconIndex = *cachedIconIndex;
		}
		else
		{
			iconIndex = m_iconFetcher->GetDefaultIconIndex(segmentPidl.Raw());
		}

		segmentIconIndices.push_back(iconIndex);

		if (!cachedIconIndex)
		{
			RetrieveUpdatedSegmentIcon(m_weakPtrFactory.GetWeakPtr(),
				segmentIconIndices.size() - 1, segmentPidl);
		}
	}

	m_segmentPidls = std::move(segmentPidls);
	m_segmentNames = std::move(segmentNames);
	m_segmentIconIndices = std::move(segmentIconIndices);

	UpdateViewSegments();
}

void AddressBar::UpdateViewSegments()
{
	// The three vectors are always assigned together, so their sizes match. The count is
	// taken from the smallest one, so that a mismatch can never read past the end.
	size_t count = std::min({ m_segmentPidls.size(), m_segmentNames.size(),
		m_segmentIconIndices.size() });

	std::vector<BreadcrumbBarView::Segment> segments;
	segments.reserve(count);

	for (size_t i = 0; i < count; i++)
	{
		segments.push_back({ m_segmentNames[i], m_segmentIconIndices[i] });
	}

	m_view->UpdateSegments(std::move(segments));
}

concurrencpp::null_result AddressBar::RetrieveUpdatedSegmentIcon(WeakPtr<AddressBar> weakSelf,
	size_t segmentIndex, PidlAbsolute pidl)
{
	auto *runtime = weakSelf->m_runtime;
	auto iconFetcher = weakSelf->m_iconFetcher;
	auto stopToken = weakSelf->m_scopedStopSource->GetToken();

	auto iconInfo = co_await iconFetcher->GetIconIndexAsync(pidl.Raw(), stopToken);

	if (!iconInfo)
	{
		co_return;
	}

	co_await ResumeOnUiThread(runtime);

	if (stopToken.stop_requested() || !weakSelf)
	{
		co_return;
	}

	if (segmentIndex >= weakSelf->m_segmentIconIndices.size()
		|| weakSelf->m_segmentPidls[segmentIndex] != pidl)
	{
		co_return;
	}

	weakSelf->m_segmentIconIndices[segmentIndex] = iconInfo->iconIndex;
	weakSelf->UpdateViewSegments();
}

bool AddressBar::IsCommandEnabled(int command) const
{
	UNREFERENCED_PARAMETER(command);

	return false;
}

void AddressBar::ExecuteCommand(int command)
{
	UNREFERENCED_PARAMETER(command);
}

DWORD AddressBar::DragEnter(IDataObject *dataObject, DWORD keyState, POINT pt, DWORD effect)
{
	m_dropMode = m_view->IsInEditMode() ? DropMode::Edit : DropMode::Breadcrumb;

	if (m_dropMode == DropMode::Edit)
	{
		CHECK(std::holds_alternative<std::monostate>(m_droppedData));
		m_droppedData = MaybeExtractDropData(dataObject);
		return GetDropEffectForDroppedData(effect);
	}

	return ShellDropTargetDelegate<int>::DragEnter(dataObject, keyState, pt, effect);
}

DWORD AddressBar::DragOver(DWORD keyState, POINT pt, DWORD effect)
{
	if (m_dropMode == DropMode::Edit)
	{
		return GetDropEffectForDroppedData(effect);
	}

	return ShellDropTargetDelegate<int>::DragOver(keyState, pt, effect);
}

void AddressBar::DragLeave()
{
	m_droppedData = {};

	if (m_dropMode == DropMode::Breadcrumb)
	{
		ShellDropTargetDelegate<int>::DragLeave();
	}

	m_dropMode = DropMode::None;
}

DWORD AddressBar::Drop(IDataObject *dataObject, DWORD keyState, POINT pt, DWORD effect)
{
	if (m_dropMode == DropMode::None)
	{
		m_dropMode = m_view->IsInEditMode() ? DropMode::Edit : DropMode::Breadcrumb;
	}

	if (m_dropMode == DropMode::Edit)
	{
		auto dropEffect = GetDropEffectForDroppedData(effect);
		auto droppedData = std::exchange(m_droppedData, DroppedData{});
		m_dropMode = DropMode::None;

		if (dropEffect == DROPEFFECT_NONE)
		{
			return DROPEFFECT_NONE;
		}

		if (const auto *pidl = std::get_if<PidlAbsolute>(&droppedData))
		{
			m_browser->OpenItem(pidl->Raw());
		}
		else if (const auto *text = std::get_if<std::wstring>(&droppedData))
		{
			m_view->SetUserText(*text);
			m_view->Focus();
			m_view->SelectAllText();
		}

		return dropEffect;
	}

	auto dropEffect = ShellDropTargetDelegate<int>::Drop(dataObject, keyState, pt, effect);
	m_dropMode = DropMode::None;

	return dropEffect;
}

int AddressBar::GetDropTargetItem(const POINT &pt)
{
	if (m_view->IsInEditMode())
	{
		return NO_DROP_TARGET;
	}

	auto segmentIndex = m_view->MaybeGetSegmentIndexAtPoint(pt);

	if (!segmentIndex || *segmentIndex >= m_segmentPidls.size())
	{
		return NO_DROP_TARGET;
	}

	return static_cast<int>(*segmentIndex);
}

PidlAbsolute AddressBar::GetPidlForTargetItem(int targetItem)
{
	if (targetItem == NO_DROP_TARGET
		|| static_cast<size_t>(targetItem) >= m_segmentPidls.size())
	{
		return nullptr;
	}

	return m_segmentPidls[static_cast<size_t>(targetItem)];
}

IUnknown *AddressBar::GetSiteForTargetItem(const PidlAbsolute &targetItemPidl)
{
	UNREFERENCED_PARAMETER(targetItemPidl);

	return nullptr;
}

bool AddressBar::IsTargetSourceOfDrop(int targetItem)
{
	UNREFERENCED_PARAMETER(targetItem);

	return false;
}

void AddressBar::UpdateUiForDrop(int targetItem, const POINT &pt)
{
	UNREFERENCED_PARAMETER(pt);

	if (targetItem == NO_DROP_TARGET)
	{
		m_view->SetDropHighlightSegment(std::nullopt);
		return;
	}

	m_view->SetDropHighlightSegment(static_cast<size_t>(targetItem));
}

void AddressBar::ResetDropUiState()
{
	m_view->SetDropHighlightSegment(std::nullopt);
}

AddressBar::DroppedData AddressBar::MaybeExtractDropData(IDataObject *dataObject)
{
	PidlAbsolute pidl;
	HRESULT hr = MaybeExtractFirstPidlFromDataObject(dataObject, pidl);

	if (SUCCEEDED(hr))
	{
		return pidl;
	}

	std::wstring text;
	hr = GetTextFromDataObject(dataObject, text);

	if (SUCCEEDED(hr))
	{
		return text;
	}

	return {};
}

HRESULT AddressBar::MaybeExtractFirstPidlFromDataObject(IDataObject *dataObject,
	PidlAbsolute &outputPidl)
{
	wil::com_ptr_nothrow<IShellItemArray> shellItems;
	RETURN_IF_FAILED(SHCreateShellItemArrayFromDataObject(dataObject, IID_PPV_ARGS(&shellItems)));

	wil::com_ptr_nothrow<IShellItem> shellItem;
	RETURN_IF_FAILED(shellItems->GetItemAt(0, &shellItem));

	PidlAbsolute pidl;
	RETURN_IF_FAILED(SHGetIDListFromObject(shellItem.get(), PidlOutParam(pidl)));

	outputPidl = std::move(pidl);

	return S_OK;
}

DWORD AddressBar::GetDropEffectForDroppedData(DWORD allowedEffects) const
{
	if (std::holds_alternative<std::monostate>(m_droppedData))
	{
		return DROPEFFECT_NONE;
	}

	if (WI_IsFlagSet(allowedEffects, DROPEFFECT_COPY))
	{
		return DROPEFFECT_COPY;
	}

	if (WI_IsFlagSet(allowedEffects, DROPEFFECT_LINK))
	{
		return DROPEFFECT_LINK;
	}

	return DROPEFFECT_NONE;
}

DWORD AddressBar::SimulateDropForTest(IDataObject *dataObject, DWORD keyState, POINT pt,
	DWORD effect)
{
	CHECK(IsInTest());

	DragEnter(dataObject, keyState, pt, effect);
	return Drop(dataObject, keyState, pt, effect);
}
