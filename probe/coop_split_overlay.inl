// The matching host calls these handoffs even when Reflex is unavailable.
extern "C" __declspec(dllexport) void coop_split_frame_v1(unsigned stage, std::uint64_t token) noexcept {
    coop_split::frameEvent(stage, token);
}

// Included in ScriptHook's overlay before ImGui draws. ReleaseBuffers
// releases the assembled texture after the chain's fence wait.
void CompositeSplit(Chain& c, ID3D12Resource* bb, D3D12_CPU_DESCRIPTOR_HANDLE rtv) {
    using namespace coop_split;
    if (!requested.load()) return;
    Layout layout{};
    coop_split::Frame frame{};
    unsigned filled = 0;
    {
        std::lock_guard lock(splitMutex);
        const auto now = GetTickCount64();
        if (!session.fresh(now)) {
            requested.store(false);
            return;
        }
        if (session.stalled(now)) {
            session.filled = 0;
            return;
        }
        if (!c.splitTexture) {
            D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT};
            auto desc = bb->GetDesc();
            desc.Flags = D3D12_RESOURCE_FLAG_NONE;
            if (desc.SampleDesc.Count != 1 || c.width < 2 || c.height < 2 ||
                FAILED(c.device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                    D3D12_RESOURCE_STATE_COPY_SOURCE, nullptr, IID_PPV_ARGS(&c.splitTexture)))) {
                session.failed = true;
                SHVI_LOG("coop split: could not allocate frame texture");
                return;
            }
            session.filled = 0;
        }
        session.presentedAt = now;
        session.display.width = c.width;
        session.display.height = c.height;
        layout = session.request.layout;
        if (session.capture(presenting, now)) frame = presenting;
        presenting = {};
        filled = session.filled;
        if (!session.statsSince) session.statsSince = now;
        ++session.presents;
        if (now - session.statsSince >= 5000) {
            const double hz = 1000.0 / (now - session.statsSince);
            SHVI_LOG("coop split: presents/s=%.1f pane updates/s P1=%.1f P2=%.1f P3=%.1f P4=%.1f frames/view=%u",
                     session.presents * hz, session.updates[0] * hz, session.updates[1] * hz,
                     session.updates[2] * hz, session.updates[3] * hz, session.request.framesPerView);
            session.statsSince = now;
            session.presents = 0;
            for (auto& count : session.updates) count = 0;
        }
    }
    if (!filled) {
        const float black[]{0, 0, 0, 1};
        c.list->ClearRenderTargetView(rtv, black, 0, nullptr);
        return;
    }

    auto* list = c.list;
    auto* texture = c.splitTexture;
    if (frame.serial) {
        const auto pane = layout.pane(frame.slot, c.width, c.height);
        const UINT left = (c.width - pane.width) / 2, top = (c.height - pane.height) / 2;
        const D3D12_BOX crop{left, top, 0, left + pane.width, top + pane.height, 1};
        D3D12_TEXTURE_COPY_LOCATION src{bb, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
        D3D12_TEXTURE_COPY_LOCATION dst{texture, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
        const D3D12_RESOURCE_BARRIER before[]{
            Transition(bb, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE),
            Transition(texture, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST)};
        list->ResourceBarrier(2, before);
        list->CopyTextureRegion(&dst, pane.x, pane.y, 0, &src, &crop);
        const D3D12_RESOURCE_BARRIER after[]{
            Transition(bb, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST),
            Transition(texture, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE)};
        list->ResourceBarrier(2, after);
    } else {
        auto toDest = Transition(bb, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_DEST);
        list->ResourceBarrier(1, &toDest);
    }
    list->CopyResource(bb, texture);
    auto restore = Transition(bb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_RENDER_TARGET);
    list->ResourceBarrier(1, &restore);

    // Hide stale pixels while filling the first cycle of a new layout.
    const float black[]{0, 0, 0, 1};
    for (unsigned i = 0; i < 4; ++i) {
        if (!((layout.mask & ~filled) & (1u << i))) continue;
        const auto p = layout.pane(i, c.width, c.height);
        const D3D12_RECT rect{LONG(p.x), LONG(p.y), LONG(p.x + p.width), LONG(p.y + p.height)};
        list->ClearRenderTargetView(rtv, black, 1, &rect);
    }
}
