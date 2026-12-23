// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#pragma once

#include "AddressBarView.h"
#include "AddressBarViewDelegate.h"
#include "BrowserCommandTarget.h"
#include "RebarBand.h"
#include "ScopedBrowserCommandTarget.h"
#include "../Helper/Pidl.h"
#include "../Helper/ScopedStopSource.h"
#include "../Helper/ShellDropTargetDelegate.h"
#include "../Helper/WeakPtr.h"
#include "../Helper/WeakPtrFactory.h"
#include <boost/signals2.hpp>
#include <concurrencpp/concurrencpp.h>
#include <memory>
#include <string>
#include <variant>
#include <vector>

class AcceleratorManager;
class AppServices;
class BrowserWindow;
class IconFetcher;
class NavigationEvents;
class NavigationRequest;
class ResourceLoader;
class Runtime;
class ShellBrowser;
class ShellBrowserEvents;
class ShellContext;
class ShellIconLoader;
class Tab;
class TabEvents;

class AddressBar :
	public RebarBand,
	public BrowserCommandTarget,
	private AddressBarViewDelegate,
	private ShellDropTargetDelegate<int>
{
public:
	AddressBar(AddressBarView *view, BrowserWindow *browser, TabEvents *tabEvents,
		ShellBrowserEvents *shellBrowserEvents, NavigationEvents *navigationEvents,
		const Runtime *runtime, IconFetcher *iconFetcher, AppServices *appServices);

	// RebarBand
	AddressBarView *GetView() override;

	// BrowserCommandTarget
	bool IsCommandEnabled(int command) const override;
	void ExecuteCommand(int command) override;

	DWORD SimulateDropForTest(IDataObject *dataObject, DWORD keyState, POINT pt, DWORD effect);

	// Only used in tests.
	const std::vector<PidlAbsolute> &GetSegmentPidlsForTesting() const;

private:
	using DroppedData = std::variant<std::monostate, PidlAbsolute, std::wstring>;

	enum class IconUpdateType
	{
		// Indicates that the icon will be fetched only if there is no cached icon available.
		FetchIfNotCached,

		// Always fetches the icon, regardless of whether a cached icon is available or not.
		AlwaysFetch
	};

	// Indicates which of the two views within the address bar a drag is currently over.
	enum class DropMode
	{
		None,
		Edit,
		Breadcrumb
	};

	// Used to indicate that an item isn't currently being dragged over a segment.
	static constexpr int NO_DROP_TARGET = -1;

	void Initialize(TabEvents *tabEvents, ShellBrowserEvents *shellBrowserEvents,
		NavigationEvents *navigationEvents);

	// AddressBarViewDelegate
	bool OnKeyPressed(UINT key) override;
	void OnBeginDrag() override;
	void OnFocused() override;
	void OnBreadcrumbSegmentClicked(size_t segmentIndex, const MouseEvent &event) override;
	void OnBreadcrumbSegmentChevronClicked(size_t segmentIndex, const POINT &ptScreen) override;
	void OnBreadcrumbOverflowChevronClicked(const POINT &ptScreen) override;
	void OnBreadcrumbEmptyAreaClicked() override;

	void OnEnterPressed();
	void OnEscapePressed();
	void FocusActiveTab();
	void OnTabSelected(const Tab &tab, const Tab *optPreviousTab);
	void OnNavigationCommitted(const NavigationRequest *request);
	void OnDirectoryPropertiesChanged(const ShellBrowser *shellBrowser);
	void UpdateTextAndIcon(const ShellBrowser *shellBrowser,
		IconUpdateType iconUpdateType = IconUpdateType::FetchIfNotCached);
	static concurrencpp::null_result RetrieveUpdatedIcon(WeakPtr<AddressBar> weakSelf,
		PidlAbsolute pidl);

	void UpdateSegments(const ShellBrowser *shellBrowser);
	void UpdateViewSegments();
	static concurrencpp::null_result RetrieveUpdatedSegmentIcon(WeakPtr<AddressBar> weakSelf,
		size_t segmentIndex, PidlAbsolute pidl);
	void ShowItemsMenu(const std::vector<PidlAbsolute> &pidls, const POINT &ptScreen);

	// DropTargetDelegate
	DWORD DragEnter(IDataObject *dataObject, DWORD keyState, POINT pt, DWORD effect) override;
	DWORD DragOver(DWORD keyState, POINT pt, DWORD effect) override;
	void DragLeave() override;
	DWORD Drop(IDataObject *dataObject, DWORD keyState, POINT pt, DWORD effect) override;

	// ShellDropTargetDelegate
	int GetDropTargetItem(const POINT &pt) override;
	PidlAbsolute GetPidlForTargetItem(int targetItem) override;
	IUnknown *GetSiteForTargetItem(const PidlAbsolute &targetItemPidl) override;
	bool IsTargetSourceOfDrop(int targetItem) override;
	void UpdateUiForDrop(int targetItem, const POINT &pt) override;
	void ResetDropUiState() override;

	static DroppedData MaybeExtractDropData(IDataObject *dataObject);
	static HRESULT MaybeExtractFirstPidlFromDataObject(IDataObject *dataObject,
		PidlAbsolute &outputPidl);
	DWORD GetDropEffectForDroppedData(DWORD allowedEffects) const;

	AddressBarView *const m_view;
	BrowserWindow *const m_browser;
	const Runtime *const m_runtime;
	IconFetcher *const m_iconFetcher;
	ShellContext *const m_shellContext;
	ShellIconLoader *const m_shellIconLoader;
	const ResourceLoader *const m_resourceLoader;
	const AcceleratorManager *const m_acceleratorManager;
	ScopedBrowserCommandTarget m_commandTarget;
	std::vector<boost::signals2::scoped_connection> m_connections;
	std::unique_ptr<ScopedStopSource> m_scopedStopSource;

	DropMode m_dropMode = DropMode::None;

	// This will only contain a non-empty value while a drop is in progress in edit mode.
	DroppedData m_droppedData;

	// The pidl, name and icon index of each segment within the current path. The first item in
	// each of these vectors refers to the root of the path.
	std::vector<PidlAbsolute> m_segmentPidls;
	std::vector<std::wstring> m_segmentNames;
	std::vector<int> m_segmentIconIndices;

	WeakPtrFactory<AddressBar> m_weakPtrFactory;
};
