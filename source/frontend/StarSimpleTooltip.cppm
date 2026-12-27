module;
import std;
import star.format;
import star.json;
import star.string;
import star.ordered_map;
import star.io_device;
import star.ref_ptr;
import star.logging;
import star.vector;
import star.casting;
import star.input_event;
import star.color;
import star.font;
import star.list;
import star.image_processing;
import star.hash;
import star.data_stream;
import star.string_view;
import star.thread;
import star.directives;
import star.bi_map;
import star.text;
import star.asset_path;
import star.listener;
import star.game_types;
import star.set;
import star.audio;
import star.map;

import star.asset_source;
import star.assets;
import star.content_runtime;
import star.configuration;
import star.application;
import star.statistics_service;
import star.p2p_networking_service;
import star.user_generated_content_service;
import star.desktop_service;
import star.image;
import star.application_controller;
import star.renderer;
import star.font_texture_group;
import star.anchor_types;
import star.text_painter;
import star.drawable;
import star.asset_texture_group;
import star.drawable_painter;
import star.gui_types;
import star.key_bindings;
import star.mixer;
import star.gui_context;
import star.widget;
import star.widget_parsing;
import star.gui_reader;
import star.pane;

export module star.simple_tooltip;

export namespace Star::simple_tooltip_builder {
[[nodiscard]] std::expected<std::shared_ptr<Pane>, StarException> build_tooltip(GuiContext& context,
                                                                                String const& text);
}

namespace Star {

std::expected<std::shared_ptr<Pane>, StarException>
simple_tooltip_builder::build_tooltip(GuiContext& context, String const& text) {
    auto binding = context.content().pin();
    auto pane = Pane::create(context);
    if (!pane)
        return pane;
    std::shared_ptr<Pane> tooltip = std::move(*pane);
    tooltip->remove_all_children();
    GuiReader reader(context);
    auto assets = binding.snapshot().get<Assets>();
    if (!assets)
        return std::unexpected(std::move(assets.error()));
    auto layout = (*assets)->json("/interface/tooltips/simpletooltip.tooltip");
    if (!layout)
        return std::unexpected(std::move(layout.error()));
    if (auto built = reader.construct(std::move(*layout), *tooltip); !built)
        return std::unexpected(std::move(built.error()));
    if (auto updated = tooltip->set_label("contentLabel", text); !updated)
        return std::unexpected(std::move(updated.error()));

    auto background = tooltip->fetch_child<Widget>("stretchBackground");
    if (!background)
        return std::unexpected(std::move(background.error()));
    auto stretchBackground = std::move(*background);
    auto contentLabelResult = tooltip->fetch_child<Widget>("contentLabel");
    if (!contentLabelResult)
        return std::unexpected(std::move(contentLabelResult.error()));
    stretchBackground->set_size(
        Vec2I{(*contentLabelResult)->size()[0] + 8, stretchBackground->size()[1]});
    tooltip->set_size(stretchBackground->size());

    return tooltip;
}

}  // namespace Star
