"""What the Line Styles panel does to a stage, without usdcc.

    python -m unittest discover -s tests/usdcc -p "*_test.py"

Run with OpenUSD's Python bindings importable (PYTHONPATH). The schemas of this checkout are used, unless
LINE_STYLES_SCHEMALESS is set: usdcc may have none.
"""

import os
import sys
import unittest

from pxr import Gf, Plug, Sdf, Usd

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
STYLES_DIR = os.path.join(ROOT, "styles")

# Before the first stage: USD reads schemas once.
SCHEMALESS = bool(os.environ.get("LINE_STYLES_SCHEMALESS"))
if not SCHEMALESS:
    Plug.Registry().RegisterPlugins(os.path.join(ROOT, "schemas"))

# The package asks for usdcc and Qt only when usdcc activates it.
sys.path.insert(0, os.path.join(ROOT, "usdcc", "line_styles", "python"))
from usdcc_line_styles import styles  # noqa: E402


def make_stage(default_prim=True):
    stage = Usd.Stage.CreateInMemory()
    world = stage.DefinePrim("/World", "Xform")
    stage.DefinePrim("/World/Group", "Xform")
    stage.DefinePrim("/World/Group/Ball", "Sphere")
    stage.DefinePrim("/World/Box", "Cube")
    if default_prim:
        stage.SetDefaultPrim(world)
    return stage


class BindingTest(unittest.TestCase):
    def test_nothing_set(self):
        stage = make_stage()
        self.assertEqual(styles.binding(stage.GetPrimAtPath("/World/Box"), "line:style"), styles.Binding(None, None))

    def test_own_and_inherited(self):
        stage = make_stage()
        thin = styles.create_style(stage, "Thin")
        thick = styles.create_style(stage, "Thick")
        styles.set_style([stage.GetPrimAtPath("/World")], "line:style", thin)
        styles.set_style([stage.GetPrimAtPath("/World/Group")], "line:style", thick)
        ball = stage.GetPrimAtPath("/World/Group/Ball")
        box = stage.GetPrimAtPath("/World/Box")
        self.assertEqual(styles.binding(ball, "line:style"), styles.Binding(thick, Sdf.Path("/World/Group")))
        self.assertEqual(styles.binding(box, "line:style"), styles.Binding(thin, Sdf.Path("/World")))
        # Each kind of line by itself.
        self.assertEqual(styles.binding(ball, "line:outline:style"), styles.Binding(None, None))

    def test_no_style_stops_what_is_above(self):
        stage = make_stage()
        thin = styles.create_style(stage, "Thin")
        styles.set_style([stage.GetPrimAtPath("/World")], "line:style", thin)
        box = stage.GetPrimAtPath("/World/Box")
        styles.set_style([box], "line:style", None)
        self.assertEqual(styles.binding(box, "line:style"), styles.Binding(None, box.GetPath()))
        self.assertTrue(box.HasRelationship("line:style"))

    def test_clear_gives_way_to_the_prim_above(self):
        stage = make_stage()
        thin = styles.create_style(stage, "Thin")
        box = stage.GetPrimAtPath("/World/Box")
        styles.set_style([stage.GetPrimAtPath("/World")], "line:style", thin)
        styles.set_style([box], "line:style", None)
        styles.clear_style([box], "line:style")
        self.assertFalse(box.HasRelationship("line:style"))
        self.assertEqual(styles.binding(box, "line:style"), styles.Binding(thin, Sdf.Path("/World")))


class StylesTest(unittest.TestCase):
    def test_create_below_the_default_prim(self):
        stage = make_stage()
        first = styles.create_style(stage, "Thin")
        second = styles.create_style(stage, "Thin")
        self.assertEqual(first, Sdf.Path("/World/LineStyles/Thin"))
        self.assertEqual(second, Sdf.Path("/World/LineStyles/Thin2"))
        self.assertEqual(stage.GetPrimAtPath("/World/LineStyles").GetTypeName(), "Scope")
        self.assertTrue(styles.is_style(stage.GetPrimAtPath(first)))
        self.assertEqual(styles.styles(stage), [first, second])
        self.assertEqual(styles.label(stage, first), "Thin")

    def test_create_without_a_default_prim(self):
        stage = make_stage(default_prim=False)
        self.assertEqual(styles.create_style(stage, "my style"), Sdf.Path("/LineStyles/my_style"))

    def test_values(self):
        stage = make_stage()
        style = stage.GetPrimAtPath(styles.create_style(stage))
        self.assertIsNone(styles.value(style, "line:width"))
        styles.set_value(style, "line:width", 2.5)
        styles.set_value(style, "line:color", Gf.Vec3f(0.5, 0, 0))
        styles.set_value(style, "line:dashes", [6, 4])
        styles.set_value(style, "line:show", False)
        self.assertEqual(styles.value(style, "line:width"), 2.5)
        self.assertEqual(styles.value(style, "line:color"), Gf.Vec3f(0.5, 0, 0))
        self.assertEqual(list(styles.value(style, "line:dashes")), [6, 4])
        self.assertIs(styles.value(style, "line:show"), False)
        self.assertEqual(style.GetAttribute("line:width").GetTypeName(), Sdf.ValueTypeNames.Float)
        self.assertFalse(style.GetAttribute("line:width").IsCustom())
        styles.clear_value(style, "line:width")
        self.assertIsNone(styles.value(style, "line:width"))

    def test_dashes_as_text(self):
        self.assertEqual(styles.parse_dashes("6 4"), [6, 4])
        self.assertEqual(styles.parse_dashes("10, 3, 0,3"), [10, 3, 0, 3])
        self.assertEqual(styles.parse_dashes(""), [])
        self.assertIsNone(styles.parse_dashes("6 x"))
        self.assertIsNone(styles.parse_dashes("6 -4"))
        self.assertEqual(styles.format_dashes([6, 4.5]), "6 4.5")
        self.assertEqual(styles.format_dashes(None), "")

    def test_colors_for_the_screen(self):
        for linear in (0.0, 0.001, 0.02, 0.18, 0.5, 1.0):
            self.assertAlmostEqual(styles.to_linear(styles.to_display(linear)), linear, places=6)
        self.assertAlmostEqual(styles.to_display(0.18), 0.4614, places=3)
        self.assertAlmostEqual(styles.to_display(2.0), 1.0)


    def test_animated_values(self):
        stage = make_stage()
        style = stage.GetPrimAtPath(styles.create_style(stage))
        self.assertFalse(styles.is_animated(style, "line:width"))
        styles.set_value(style, "line:width", 1.5)
        self.assertFalse(styles.is_animated(style, "line:width"))
        style.GetAttribute("line:width").Set(2.0, 10)
        self.assertTrue(styles.is_animated(style, "line:width"))
        self.assertEqual(styles.value(style, "line:width", 10), 2.0)


class MotionTest(unittest.TestCase):
    def test_nothing_set(self):
        self.assertEqual(styles.motion(make_stage().GetPrimAtPath("/World/Box")), styles.Motion(None, None))

    def test_the_nearest_prim_says_it(self):
        stage = make_stage()
        world, group = stage.GetPrimAtPath("/World"), stage.GetPrimAtPath("/World/Group")
        ball, box = stage.GetPrimAtPath("/World/Group/Ball"), stage.GetPrimAtPath("/World/Box")
        styles.set_motion([world], "smear")
        styles.set_motion([group], "none")
        self.assertEqual(styles.motion(box), styles.Motion("smear", world.GetPath()))
        self.assertEqual(styles.motion(ball), styles.Motion("none", group.GetPath()))
        attribute = world.GetAttribute("line:motion")
        self.assertEqual(attribute.GetTypeName(), Sdf.ValueTypeNames.Token)
        self.assertFalse(attribute.IsCustom())

    def test_clear_takes_all_of_it_back(self):
        stage = make_stage()
        world, box = stage.GetPrimAtPath("/World"), stage.GetPrimAtPath("/World/Box")
        styles.set_motion([world], "lines")
        styles.set_motion([box], "smear")
        styles.set_value(box, "line:motion:length", 2.0)
        styles.set_value(box, styles.JOINTS, ["LeftHand", "RightHand"])
        self.assertEqual(styles.value(box, "line:motion:length"), 2.0)
        self.assertEqual(list(styles.value(box, styles.JOINTS)), ["LeftHand", "RightHand"])
        styles.clear_motion([box])
        self.assertEqual(box.GetAuthoredPropertiesInNamespace("line:motion"), [])
        self.assertFalse(box.GetAttribute("line:motion").HasAuthoredValue())
        self.assertEqual(styles.motion(box), styles.Motion("lines", world.GetPath()))

    def test_it_may_change_with_the_frame(self):
        stage = make_stage()
        world, box = stage.GetPrimAtPath("/World"), stage.GetPrimAtPath("/World/Box")
        styles.set_motion([world], "none")
        attribute = world.GetAttribute("line:motion")
        attribute.Set("smear", 1)
        attribute.Set("none", 18)
        self.assertTrue(styles.is_animated(world, styles.MOTION))
        self.assertEqual(styles.motion(box, 12).kind, "smear")
        self.assertEqual(styles.motion(box, 18).kind, "none")

    def test_not_on_the_settings_of_a_picture(self):
        stage = make_stage()
        self.assertTrue(styles.can_move(stage.GetPrimAtPath("/World/Box")))
        self.assertFalse(styles.can_move(stage.DefinePrim("/Render", "RenderSettings")))

    def test_joints_as_text(self):
        self.assertEqual(styles.parse_joints("LeftHand, RightHand"), ["LeftHand", "RightHand"])
        self.assertEqual(styles.parse_joints("Hips/Spine/LeftHand  LeftHand /"), ["LeftHand"])
        self.assertEqual(styles.parse_joints(" "), [])
        self.assertEqual(styles.format_joints(["LeftHand", "RightHand"]), "LeftHand RightHand")
        self.assertEqual(styles.format_joints(None), "")


@unittest.skipIf(SCHEMALESS, "without the schemas")
class SchemaTest(unittest.TestCase):
    """The schemas give prims attributes and relationships that nobody authored."""

    def test_a_default_is_no_value(self):
        stage = make_stage()
        style = stage.GetPrimAtPath(styles.create_style(stage))
        self.assertIn("LineLookAPI", style.GetAppliedSchemas())
        for name in styles.FIELDS:
            self.assertTrue(style.HasAttribute(name), name)
            self.assertIsNone(styles.value(style, name), name)
            self.assertFalse(styles.is_animated(style, name), name)

    def test_a_relationship_nobody_authored_asks_for_nothing(self):
        stage = make_stage()
        thin = styles.create_style(stage, "Thin")
        world, box = stage.GetPrimAtPath("/World"), stage.GetPrimAtPath("/World/Box")
        styles.set_style([world], "line:style", thin)
        box.AddAppliedSchema("LineStyleBindingAPI")
        self.assertTrue(box.HasRelationship("line:style"))
        self.assertEqual(styles.binding(box, "line:style"), styles.Binding(thin, world.GetPath()))
        styles.set_style([box], "line:style", None)
        self.assertEqual(styles.binding(box, "line:style"), styles.Binding(None, box.GetPath()))
        styles.clear_style([box], "line:style")
        self.assertEqual(styles.binding(box, "line:style"), styles.Binding(thin, world.GetPath()))

    def test_the_panel_knows_what_the_schemas_have(self):
        registry = Usd.SchemaRegistry()
        relationships = registry.FindAppliedAPIPrimDefinition("LineStyleBindingAPI").GetPropertyNames()
        self.assertEqual({name for name, _ in styles.SLOTS}, set(relationships))
        style = registry.FindConcretePrimDefinition("LineStyle")
        for name, kind in styles.FIELDS.items():
            self.assertEqual(style.GetAttributeDefinition(name).GetTypeName(), kind, name)
        motion = registry.FindAppliedAPIPrimDefinition("LineMotionAPI")
        self.assertEqual({styles.MOTION, *styles.MOTION_FIELDS}, set(motion.GetPropertyNames()))
        for name, kind in styles.MOTION_FIELDS.items():
            self.assertEqual(motion.GetAttributeDefinition(name).GetTypeName(), kind, name)
        words = motion.GetAttributeDefinition(styles.MOTION).GetMetadata("allowedTokens")
        self.assertEqual({"none", *(kind for kind, _ in styles.MOTIONS)}, set(words))

    def test_a_motion_nobody_authored_says_nothing(self):
        stage = make_stage()
        world, box = stage.GetPrimAtPath("/World"), stage.GetPrimAtPath("/World/Box")
        styles.set_motion([world], "smear")
        box.AddAppliedSchema("LineMotionAPI")
        self.assertTrue(box.HasAttribute("line:motion"))
        self.assertEqual(styles.motion(box), styles.Motion("smear", world.GetPath()))
        self.assertIsNone(styles.value(box, "line:motion:length"))


class PresetTest(unittest.TestCase):
    def test_the_presets_that_come_with_the_renderer(self):
        found = styles.presets(STYLES_DIR)
        names = [preset.name for preset in found]
        self.assertEqual(len(names), 29)
        self.assertEqual(len(set(names)), 29)
        brush = next(preset for preset in found if preset.name == "BrushPen")
        self.assertEqual(brush.group, "Ink")
        self.assertTrue(brush.doc)
        self.assertEqual(next(preset for preset in found if preset.name == "Charcoal").group, "Dry media")
        self.assertEqual(styles.presets(os.path.join(STYLES_DIR, "none")), [])

    def test_every_preset_draws_as_a_reference_to_it_would(self):
        for preset in styles.presets(STYLES_DIR):
            with self.subTest(preset=preset.name):
                stage = make_stage()
                box = stage.GetPrimAtPath("/World/Box")
                scope = styles.apply_preset(stage, [box], preset)
                self.assertEqual(scope, Sdf.Path("/World/LineStyles").AppendChild(preset.name))

                wanted = Usd.Stage.CreateInMemory()
                reference = wanted.DefinePrim("/Box")
                reference.GetReferences().AddReference(preset.file, "/" + preset.name)
                relationships = [rel.GetName() for rel in reference.GetAuthoredRelationships()]
                self.assertTrue(relationships)
                self.assertEqual([rel.GetName() for rel in box.GetAuthoredRelationships()], relationships)
                for relationship in relationships:
                    copied = stage.GetPrimAtPath(styles.binding(box, relationship).style)
                    original = wanted.GetPrimAtPath(reference.GetRelationship(relationship).GetTargets()[0])
                    self.assertTrue(styles.is_style(copied), relationship)
                    self.assertEqual(copied.GetName(), original.GetName())
                    # The values that reach the renderer, those from a style it inherits included.
                    values = {attribute.GetName(): attribute.Get() for attribute in original.GetAuthoredAttributes()}
                    self.assertTrue(values)
                    self.assertEqual({attribute.GetName(): attribute.Get() for attribute in copied.GetAuthoredAttributes()}, values)

    def test_a_preset_replaces_the_one_before(self):
        found = {preset.name: preset for preset in styles.presets(STYLES_DIR)}
        stage = make_stage()
        box = stage.GetPrimAtPath("/World/Box")
        styles.apply_preset(stage, [box], found["LineAndWash"])
        self.assertTrue(box.HasRelationship("line:under:style"))
        styles.apply_preset(stage, [box], found["TechnicalPen"])
        self.assertFalse(box.HasRelationship("line:under:style"))
        self.assertEqual(styles.binding(box, "line:style").style, Sdf.Path("/World/LineStyles/TechnicalPen/Line"))

    def test_a_preset_in_the_stage_keeps_its_changes(self):
        found = {preset.name: preset for preset in styles.presets(STYLES_DIR)}
        stage = make_stage()
        box, ball = stage.GetPrimAtPath("/World/Box"), stage.GetPrimAtPath("/World/Group/Ball")
        styles.apply_preset(stage, [box], found["TechnicalPen"])
        line = stage.GetPrimAtPath("/World/LineStyles/TechnicalPen/Line")
        styles.set_value(line, "line:width", 7)
        styles.apply_preset(stage, [ball], found["TechnicalPen"])
        self.assertEqual(styles.value(line, "line:width"), 7)
        self.assertEqual(styles.binding(ball, "line:style").style, line.GetPath())

    def test_the_stage_needs_no_other_file(self):
        found = {preset.name: preset for preset in styles.presets(STYLES_DIR)}
        stage = make_stage()
        styles.apply_preset(stage, [stage.GetPrimAtPath("/World/Box")], found["GPen"])
        text = stage.GetRootLayer().ExportToString()
        self.assertNotIn("ink.usda", text)
        self.assertNotIn("</GPen/", text)  # An inherited style is the one in the stage.
        outline = stage.GetPrimAtPath("/World/LineStyles/GPen/Outline")
        self.assertEqual(outline.GetInherits().GetAllDirectInherits(), [Sdf.Path("/World/LineStyles/GPen/Line")])


if __name__ == "__main__":
    unittest.main()
