// SPDX-License-Identifier: GPL-3.0-or-later
// Included by PortalManager.cpp for the windows-only build. A window
// owns a render scene, never a gameplay portal or a passage for actors.
void Update(float a_delta)
{
    windowFrame.Begin();
    CheckSchedule(a_delta);
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* here = player ? player->GetParentCell() : nullptr;
    if (!here || !enabled) return;

    failedCooldown -= a_delta;
    attachHoldoff -= a_delta;
    const bool inside = here->IsInteriorCell();
    if (!inside && RemoteCell::PersistentToHang()) {
        RemoteCell::HangHandedPersistent();
    }
    if (attachHoldoff > 0.f || player->GetPlayerRuntimeData().queuedTargetLoc.isValid) return;
    ReadMemoryNow(a_delta);
    UnloadLeft(a_delta);

    // A cell can span hundreds of windows. Rescan the nearby surveyed
    // geometry four times a second, but render the visible glass every frame.
    static RE::FormID surveyedSpace = 0;
    static float scanIn = 0.f;
    const auto space = SpaceOf(here);
    if (space != surveyedSpace || (scanIn -= a_delta) <= 0.f) {
        scanIn = 0.25f;
        surveyedSpace = space;
        warmTargets.clear();
        facade.reset();
        const auto nearby = Portal::Render::NearbyWindows(here, player->GetPosition(),
            inside ? 3600.f : kWarmDistance + kWarmMargin);
        if (inside) {
            if (!nearby.empty()) facade = nearby.front();
            // The two copies of Black-Briar cover the entire room. Crossing
            // the aisle must not unload a valid street just because the
            // other entrance is now nearer. Revalidate the original bank.
            if (facade && facade->cell == MeaderyGlass::Room && windowStreet &&
                facade->inside != windowStreet->sourceDoor && remote.Healthy()) {
                const auto held = Portal::Render::WindowFacade(here, player->GetPosition(), windowStreet->sourceDoor);
                if (held && held->inside == windowStreet->sourceDoor && held->outside == windowStreet->linkedDoor &&
                    held->world == MeaderyGlass::World(held->inside, held->outside)) {
                    facade = held;
                }
            }
        } else {
            for (const auto& pane : nearby) {
                warmTargets.push_back({ pane.cell, pane.distance, pane.distance,
                    pane.outside, pane.inside, true });
            }
        }
    }

    if (remote.Attached() && (!remote.Healthy() || remote.SceneTimedOut())) {
        failedCell = remote.Cell() ? remote.Cell()->GetFormID() : 0;
        failedCooldown = kRetryCooldown;
        ReleaseShown("window view unavailable");
    }
    if (inside) {
        if (!warm.empty()) ReleaseWarm("left the street");
        UpdateWindowStreet(here, false, a_delta);
    } else {
        if (windowStreet) ReleaseShown("left the room");
        UpdateWarm(here, a_delta);
    }

    arrivalPath.Update(a_delta, here, remote, guardStreet, warm);

    // Hide the remote lights from the player's main view. Each pane pass
    // selects the matching scene while rendering the far side of its glass.
    std::vector<RE::TESObjectCELL*> unshown;
    const auto collect = [&](const RemoteCell& held) {
        for (auto* cell : held.Cells()) {
            if (cell != here) unshown.push_back(cell);
        }
    };
    collect(remote);
    for (const auto& room : warm) collect(room);
    MergedCull::SetUnshown(std::move(unshown));
    const bool hasStreet = WindowStreet().has_value();
    for (int slot = 0; slot < kMaxShownRooms; ++slot) {
        LightOcclusion::SetWorld(slot, slot == 0 && hasStreet ? remote.Cell()->GetbhkWorld() : nullptr);
    }
    SetShownCells(hasStreet, WindowRooms(true));
    windowFrame.Ready(here->GetFormID(), a_delta);
}

