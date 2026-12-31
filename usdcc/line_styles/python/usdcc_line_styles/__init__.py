"""Line Styles: a side panel for usdcc that sets what the lines of prims look like in usdcc NPR.

It comes with the usdcc NPR pack. From a checkout it loads with

    usdcc --plugin-path <checkout>/usdcc

`styles` is what it does to a stage and needs OpenUSD only. `panel` is the window.
"""

import os

# Not by the plugin's id, which is the pack's where usdcc installed it: the saved layout knows the panel by this.
PANEL_ID = "org.usdcc.line-styles.panel"


def styles_folder(plugin_folder):
    """Where the presets are: with the renderer that is installed, or else in this checkout."""
    from pxr import Plug

    folders = []
    renderer = Plug.Registry().GetPluginWithName("hdUsdccNpr")
    if renderer:
        folders.append(os.path.join(renderer.resourcePath, "styles"))
    folders.append(os.path.normpath(os.path.join(plugin_folder, "..", "..", "styles")))
    return next((folder for folder in folders if os.path.isdir(folder)), "")


def activate(plugin):
    import usdcc.app
    import usdcc.ui
    import usdcc.usd

    from . import panel, styles

    folder = styles_folder(plugin.folder)
    if not folder:
        plugin.log.warning("No presets: the styles of usdcc NPR were not found.")
    side_panel = usdcc.ui.SidePanel("Line Styles")
    side_panel.setWidget(panel.StylePanel(styles.presets(folder), plugin.log))
    usdcc.app.add_side_panel(side_panel, "right", id=PANEL_ID)
    # The Attribute Editor's dialog for a target then offers styles only.
    usdcc.usd.set_relationship_targets(
        "npr:*style", types=[styles.STYLE_TYPE], single=True, reason="The lines are drawn as a LineStyle prim says.")
    # An exact name wins over a pattern.
    usdcc.usd.set_relationship_targets(
        "npr:frame:style", types=["FrameStyle"], single=True, reason="The object is stylized as a FrameStyle prim says.")


def deactivate(plugin):
    pass
