"""The Line Styles panel: presets and styles for the selected prims, and the main values of a style.

Every change is one undo step in the stage's edit target. The panel shows the current stage and
follows its selection.
"""

from __future__ import annotations

from pxr import Gf
from PySide6 import QtCore, QtGui, QtWidgets

import usdcc.app
import usdcc.usd

from . import styles

INHERIT, NO_STYLE, STYLE, NEW = "inherit", "none", "style", "new"

# What a value starts with when it is turned on.
DEFAULTS = {
    "line:show": True,
    "line:width": 1.5,
    "line:color": Gf.Vec3f(0, 0, 0),
    "line:opacity": 1.0,
    "line:dashes": [6.0, 4.0],
}
FIELD_TIP = "Off: the style leaves this to the style for all lines, and then to the renderer's settings."
ANIMATED_TIP = "It has time samples. Select the style to change them in the Attribute Editor."
FIELD_TITLES = {
    "line:width": "Width",
    "line:color": "Color",
    "line:opacity": "Opacity",
    "line:dashes": "Dashes",
    "line:show": "Show",
}
# The state of the rows is read from this many prims of a large selection. Changes go to all of them.
MOST_PRIMS_READ = 200


def _to_qcolor(linear) -> QtGui.QColor:
    return QtGui.QColor.fromRgbF(*(styles.to_display(part) for part in linear))


def _to_linear(color: QtGui.QColor) -> Gf.Vec3f:
    return Gf.Vec3f(*(styles.to_linear(part) for part in (color.redF(), color.greenF(), color.blueF())))


class StylePanel(QtWidgets.QWidget):
    def __init__(self, presets, log) -> None:
        super().__init__()
        self._log = log
        self._stage = None
        self._prims = []  # The selected prims that can ask for a style
        self._styles = None  # The stage's style prims; None: to be read again
        self._edited = None  # The path of the style whose values show
        self._follow = True  # The selection changed, so the values show its style
        self._filling = False
        self._stale = True
        self._choices = {}  # relationship: what each entry of its box stands for
        self._color = DEFAULTS["line:color"]

        content = QtWidgets.QWidget()
        layout = QtWidgets.QVBoxLayout(content)
        self.selection = QtWidgets.QLabel()
        self.selection.setObjectName("lineStylesSelection")
        self.selection.setWordWrap(True)
        layout.addWidget(self.selection)
        layout.addWidget(self._preset_row(presets))
        layout.addWidget(self._lines_group())
        layout.addWidget(self._style_group())
        self.status = QtWidgets.QLabel()
        self.status.setObjectName("lineStylesStatus")
        self.status.setWordWrap(True)
        layout.addWidget(self.status)
        layout.addStretch(1)

        scroll = QtWidgets.QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QtWidgets.QFrame.Shape.NoFrame)
        scroll.setWidget(content)
        outer = QtWidgets.QVBoxLayout(self)
        outer.setContentsMargins(0, 0, 0, 0)
        outer.addWidget(scroll)

        self._timer = QtCore.QTimer(self)
        self._timer.setSingleShot(True)
        self._timer.setInterval(0)
        self._timer.timeout.connect(self.refresh)
        connections = [
            usdcc.app.connect("selection_changed", self._selection_changed),
            usdcc.app.connect("current_stage_changed", self._stage_changed),
            usdcc.app.connect("stage_edited", self._stage_edited),
            usdcc.app.connect("stage_closed", self._stage_changed),
            usdcc.app.connect("time_changed", self._time_changed),
        ]
        self.destroyed.connect(lambda: [connection.disconnect() for connection in connections])
        self.refresh()

    # What it is made of.

    def _preset_row(self, presets) -> QtWidgets.QWidget:
        row = QtWidgets.QWidget()
        layout = QtWidgets.QHBoxLayout(row)
        layout.setContentsMargins(0, 0, 0, 0)
        self.preset_box = QtWidgets.QComboBox()
        self.preset_box.setObjectName("lineStylesPreset")
        self._presets = []  # By entry; None for a heading
        group = None
        for preset in presets:
            if preset.group != group:
                group = preset.group
                self.preset_box.addItem(group)
                self.preset_box.model().item(self.preset_box.count() - 1).setEnabled(False)
                self._presets.append(None)
            self.preset_box.addItem("    " + preset.name)
            self.preset_box.setItemData(self.preset_box.count() - 1, preset.doc, QtCore.Qt.ItemDataRole.ToolTipRole)
            self._presets.append(preset)
        if presets:
            self.preset_box.setCurrentIndex(1)
        self.apply_button = QtWidgets.QPushButton("Apply")
        self.apply_button.setObjectName("lineStylesApply")
        self.apply_button.setToolTip("Draws the selected prims, and what is below them, in this look. "
                                     "Its styles are copied into the stage.")
        self.apply_button.clicked.connect(self._apply_preset)
        layout.addWidget(QtWidgets.QLabel("Preset"))
        layout.addWidget(self.preset_box, 1)
        layout.addWidget(self.apply_button)
        return row

    def _lines_group(self) -> QtWidgets.QWidget:
        self.lines_group = QtWidgets.QGroupBox("Lines")
        grid = QtWidgets.QGridLayout(self.lines_group)
        grid.setColumnStretch(1, 1)
        self.boxes = {}
        self.edit_buttons = {}
        for row, (relationship, title) in enumerate(styles.SLOTS):
            box = QtWidgets.QComboBox()
            box.setObjectName("lineStyles." + relationship)
            box.setSizeAdjustPolicy(QtWidgets.QComboBox.SizeAdjustPolicy.AdjustToMinimumContentsLengthWithIcon)
            box.activated.connect(lambda index, relationship=relationship: self._style_picked(relationship, index))
            button = QtWidgets.QToolButton()
            button.setText("Edit")
            button.setToolTip("Shows this style's values below.")
            button.clicked.connect(lambda _=False, relationship=relationship: self._edit_row(relationship))
            grid.addWidget(QtWidgets.QLabel(title), row, 0)
            grid.addWidget(box, row, 1)
            grid.addWidget(button, row, 2)
            self.boxes[relationship] = box
            self.edit_buttons[relationship] = button
        return self.lines_group

    def _style_group(self) -> QtWidgets.QWidget:
        self.style_group = QtWidgets.QGroupBox("Style")
        layout = QtWidgets.QVBoxLayout(self.style_group)
        top = QtWidgets.QHBoxLayout()
        self.style_box = QtWidgets.QComboBox()
        self.style_box.setObjectName("lineStylesStyle")
        self.style_box.setSizeAdjustPolicy(QtWidgets.QComboBox.SizeAdjustPolicy.AdjustToMinimumContentsLengthWithIcon)
        self.style_box.activated.connect(self._edited_picked)
        new_button = QtWidgets.QPushButton("New")
        new_button.setToolTip("A new style, which no prim asks for yet.")
        new_button.clicked.connect(self._new_style)
        self.select_button = QtWidgets.QPushButton("Select")
        self.select_button.setToolTip("Selects the style's prim. The Attribute Editor then shows all of its values.")
        self.select_button.clicked.connect(self._select_style)
        top.addWidget(self.style_box, 1)
        top.addWidget(new_button)
        top.addWidget(self.select_button)
        layout.addLayout(top)

        form = QtWidgets.QGridLayout()
        form.setColumnStretch(1, 1)
        self.checks = {}
        self.editors = {}
        self.width_box = QtWidgets.QDoubleSpinBox()
        self.width_box.setRange(0, 1000)
        self.width_box.setSingleStep(0.5)
        self.width_box.setSuffix(" px")
        self.opacity_box = QtWidgets.QDoubleSpinBox()
        self.opacity_box.setRange(0, 1)
        self.opacity_box.setSingleStep(0.05)
        for name, box in (("line:width", self.width_box), ("line:opacity", self.opacity_box)):
            box.setKeyboardTracking(False)  # One undo step for a number that is typed
            box.valueChanged.connect(lambda number, name=name: self._set_value(name, float(number)))
        self.color_button = QtWidgets.QPushButton()
        self.color_button.setIconSize(QtCore.QSize(48, 14))
        self.color_button.clicked.connect(self._pick_color)
        self.dashes_edit = QtWidgets.QLineEdit()
        self.dashes_edit.setPlaceholderText("Solid")
        self.dashes_edit.setToolTip("Lengths of dashes and gaps in turn, as multiples of the width. "
                                    "A dash of 0 is a dot. Empty is a solid line.")
        self.dashes_edit.editingFinished.connect(self._dashes_edited)
        self.show_box = QtWidgets.QCheckBox("Lines are drawn")
        self.show_box.toggled.connect(lambda on: self._set_value("line:show", bool(on)))
        editors = {"line:width": self.width_box, "line:color": self.color_button, "line:opacity": self.opacity_box,
                   "line:dashes": self.dashes_edit, "line:show": self.show_box}
        for row, (name, title) in enumerate(FIELD_TITLES.items()):
            check = QtWidgets.QCheckBox(title)
            check.setObjectName("lineStylesHas." + name)
            check.toggled.connect(lambda on, name=name: self._value_toggled(name, on))
            editors[name].setObjectName("lineStylesValue." + name)
            form.addWidget(check, row, 0)
            form.addWidget(editors[name], row, 1)
            self.checks[name] = check
            self.editors[name] = editors[name]
        layout.addLayout(form)
        hint = QtWidgets.QLabel("A style has many more values, for lines by hand, pencil and paint. "
                                "Select it to see them in the Attribute Editor.")
        hint.setWordWrap(True)
        hint.setEnabled(False)
        layout.addWidget(hint)
        return self.style_group

    # What the app tells.

    def _selection_changed(self, *_) -> None:
        self._follow = True
        self._schedule()

    def _stage_changed(self, *_) -> None:
        # Not kept until the panel shows again: a closed stage would stay in memory.
        self._stage = None
        self._prims = []
        self._styles = None
        self._follow = True
        self._schedule()

    def _stage_edited(self, stage, resynced, changed) -> None:
        # Inside USD's notice: only note it.
        if resynced:
            self._styles = None
        self._schedule()

    def _time_changed(self, *_) -> None:
        style = self._style_prim()
        if style and any(styles.is_animated(style, name) for name in styles.FIELDS):
            self._schedule()

    def _schedule(self) -> None:
        self._stale = True
        if self.isVisible():
            self._timer.start()

    def showEvent(self, event: QtGui.QShowEvent) -> None:  # noqa: N802 (Qt's name)
        super().showEvent(event)
        if self._stale:
            self._timer.start()

    # Showing the stage.

    def refresh(self) -> None:
        self._stale = False
        self._filling = True
        try:
            self._fill()
        finally:
            self._filling = False

    def _fill(self) -> None:
        stage = usdcc.usd.current_stage()
        self._stage = stage
        selected = []
        if stage is not None:
            selected = [prim for prim in (stage.GetPrimAtPath(path) for path in usdcc.usd.selected_paths(stage)) if prim]
            if self._styles is None:
                self._styles = styles.styles(stage)
        self._prims = [prim for prim in selected if not styles.is_style(prim)]
        selected_styles = [prim.GetPath() for prim in selected if styles.is_style(prim)]

        if stage is None:
            self.selection.setText("No stage is open.")
        elif not self._prims and selected_styles:
            self.selection.setText("A line style. Its values are below.")
        elif not self._prims:
            self.selection.setText("Select prims to say what their lines look like.")
        elif len(self._prims) == 1:
            self.selection.setText(str(self._prims[0].GetPath()))
        else:
            self.selection.setText("%d prims" % len(self._prims))
        self.preset_box.setEnabled(bool(self._presets))
        self.apply_button.setEnabled(bool(self._prims) and bool(self._presets))
        self.lines_group.setEnabled(bool(self._prims))
        self.style_group.setEnabled(stage is not None)

        read = self._prims[:MOST_PRIMS_READ]
        for relationship, _ in styles.SLOTS:
            self._fill_row(relationship, read)

        known = self._styles or []
        if self._follow:
            self._follow = False
            first = styles.binding(read[0], "line:style").style if read else None
            if selected_styles:
                self._edited = selected_styles[0]
            elif first is not None:
                self._edited = first
        if self._edited not in known:
            self._edited = known[0] if known else None
        self._fill_style(known)

    def _fill_row(self, relationship: str, prims) -> None:
        stage = self._stage
        box = self.boxes[relationship]
        box.clear()
        choices = []

        def add(text, choice, tip=""):
            box.addItem(text)
            if tip:
                box.setItemData(box.count() - 1, tip, QtCore.Qt.ItemDataRole.ToolTipRole)
            choices.append(choice)

        def separator():
            box.insertSeparator(box.count())
            choices.append(None)

        bindings = [styles.binding(prim, relationship) for prim in prims]
        states = set()
        for prim, found in zip(prims, bindings):
            if found.source != prim.GetPath():
                states.add((INHERIT, None))
            else:
                states.add((STYLE, found.style) if found.style else (NO_STYLE, None))
        above = {styles.binding(prim.GetParent(), relationship) for prim in prims}
        if len(above) != 1:
            add("As above", (INHERIT, None), "What the prims above ask for.")
        else:
            (found,) = above
            if found.source is None:
                add("Not set", (INHERIT, None), "No prim above asks for a style. The renderer's settings decide.")
            elif found.style is None:
                add("No style (above)", (INHERIT, None), "From %s" % found.source)
            else:
                add("%s (above)" % styles.label(stage, found.style), (INHERIT, None), "From %s" % found.source)
        add("No style", (NO_STYLE, None), "Only the renderer's settings, whatever the prims above ask for.")
        if self._styles:
            separator()
        for path in self._styles or ():
            add(styles.label(stage, path), (STYLE, path), str(path))
        separator()
        add("New Style...", (NEW, None))

        if len(states) == 1:
            box.setCurrentIndex(choices.index(next(iter(states))))
        elif states:
            box.insertItem(0, "Mixed")
            box.model().item(0).setEnabled(False)
            choices.insert(0, None)
            box.setCurrentIndex(0)
        self._choices[relationship] = choices
        effective = {found.style for found in bindings}
        self.edit_buttons[relationship].setEnabled(len(effective) == 1 and None not in effective)

    def _fill_style(self, known) -> None:
        stage = self._stage
        self.style_box.clear()
        for path in known:
            self.style_box.addItem(styles.label(stage, path))
            self.style_box.setItemData(self.style_box.count() - 1, str(path), QtCore.Qt.ItemDataRole.ToolTipRole)
        style = stage.GetPrimAtPath(self._edited) if stage is not None and self._edited else None
        if style:
            self.style_box.setCurrentIndex(known.index(self._edited))
        self.style_box.setEnabled(bool(known))
        self.select_button.setEnabled(bool(style))
        time = usdcc.usd.current_time(stage) if style else 0.0
        for name, check in self.checks.items():
            animated = bool(style) and styles.is_animated(style, name)
            found = None
            if style:
                found = styles.value(style, name, time) if animated else styles.value(style, name)
            check.setEnabled(bool(style) and not animated)
            check.setChecked(found is not None)
            check.setToolTip(ANIMATED_TIP if animated else FIELD_TIP)
            self.editors[name].setEnabled(found is not None and not animated)
            self._show_value(name, DEFAULTS[name] if found is None else found)

    def _show_value(self, name: str, value) -> None:
        if name == "line:width":
            self.width_box.setValue(value)
        elif name == "line:opacity":
            self.opacity_box.setValue(value)
        elif name == "line:show":
            self.show_box.setChecked(bool(value))
        elif name == "line:dashes":
            self.dashes_edit.setText(styles.format_dashes(value))
        else:
            self._color = Gf.Vec3f(*value)
            swatch = QtGui.QPixmap(self.color_button.iconSize())
            swatch.fill(_to_qcolor(self._color))
            self.color_button.setIcon(QtGui.QIcon(swatch))

    # Changing the stage.

    def _edit(self, description: str, change) -> bool:
        """One undo step. What goes wrong shows at the bottom, such as a prim of an instance that can't be edited."""
        self.status.clear()
        try:
            with usdcc.usd.edit(description, self._stage):
                change()
        except Exception as error:  # noqa: BLE001 (USD raises many kinds)
            self._log.warning("%s: %s", description, error)
            self.status.setText("%s: %s" % (description, error))
            return False
        finally:
            self._styles = None
            self.refresh()
        return True

    def _ask_name(self) -> str | None:
        name, accepted = QtWidgets.QInputDialog.getText(self, "New Line Style", "Name:", text="Style")
        return name if accepted and name.strip() else None

    def _apply_preset(self) -> None:
        preset = self._presets[self.preset_box.currentIndex()] if self._presets else None
        if preset is None or not self._prims:
            return
        self._follow = True
        self._edit("Apply Line Preset %s" % preset.name, lambda: styles.apply_preset(self._stage, self._prims, preset))

    def _style_picked(self, relationship: str, index: int) -> None:
        if self._filling:
            return
        choice = self._choices[relationship][index]
        if choice is None:
            return
        kind, path = choice
        prims = self._prims
        if kind == INHERIT:
            self._edit("Clear Line Style", lambda: styles.clear_style(prims, relationship))
        elif kind == NO_STYLE:
            self._edit("Set No Line Style", lambda: styles.set_style(prims, relationship, None))
        elif kind == STYLE:
            self._edited = path
            self._edit("Set Line Style", lambda: styles.set_style(prims, relationship, path))
        else:
            name = self._ask_name()
            if name is None:
                self.refresh()  # Back to what it showed
                return

            def create():
                self._edited = styles.create_style(self._stage, name)
                styles.set_style(prims, relationship, self._edited)

            self._edit("New Line Style", create)

    def _edit_row(self, relationship: str) -> None:
        found = {styles.binding(prim, relationship).style for prim in self._prims[:MOST_PRIMS_READ]}
        if len(found) == 1 and None not in found:
            (self._edited,) = found
            self.refresh()

    def _edited_picked(self, index: int) -> None:
        if not self._filling and self._styles and 0 <= index < len(self._styles):
            self._edited = self._styles[index]
            self.refresh()

    def _new_style(self) -> None:
        name = self._ask_name()
        if name is None or self._stage is None:
            return

        def create():
            self._edited = styles.create_style(self._stage, name)

        self._edit("New Line Style", create)

    def _select_style(self) -> None:
        if self._stage is not None and self._edited:
            usdcc.usd.select([self._edited], self._stage)

    def _style_prim(self):
        return self._stage.GetPrimAtPath(self._edited) if self._stage is not None and self._edited else None

    def _value_toggled(self, name: str, on: bool) -> None:
        style = self._style_prim()
        if self._filling or not style:
            return
        if on:
            self._edit("Edit Line Style", lambda: styles.set_value(style, name, DEFAULTS[name]))
        else:
            self._edit("Edit Line Style", lambda: styles.clear_value(style, name))

    def _set_value(self, name: str, value) -> None:
        style = self._style_prim()
        if self._filling or not style:
            return
        self._edit("Edit Line Style", lambda: styles.set_value(style, name, value))

    def _pick_color(self) -> None:
        color = QtWidgets.QColorDialog.getColor(_to_qcolor(self._color), self, "Line Color")
        if color.isValid():
            self._set_value("line:color", _to_linear(color))

    def _dashes_edited(self) -> None:
        style = self._style_prim()
        if self._filling or not style:
            return
        dashes = styles.parse_dashes(self.dashes_edit.text())
        if dashes is None:
            self.status.setText("Dashes are lengths of dashes and gaps, such as 6 4.")
            return
        if dashes != list(styles.value(style, "line:dashes") or ()):
            self._set_value("line:dashes", dashes)
