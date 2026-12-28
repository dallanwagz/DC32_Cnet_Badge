/// The reusable pieces of DESIGN.md "Components" that are not LEDs or sliders.
library;

import 'dart:math' as math;

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import 'icons.dart';
import 'tokens.dart';

/// Anything that can be tapped: at least 44 x 44, a pressed state, and a button for screen readers.
class Pressable extends StatefulWidget {
  const Pressable({
    super.key,
    required this.onTap,
    required this.child,
    this.label,
    this.hint,
    this.selected,
    this.inGroup = false,
  });

  final VoidCallback? onTap;
  final Widget child;

  /// Replaces the child's own text for screen readers.
  final String? label;
  final String? hint;
  final bool? selected;

  /// One of a set where only one can be on.
  final bool inGroup;

  @override
  State<Pressable> createState() => _PressableState();
}

class _PressableState extends State<Pressable> {
  bool _down = false;

  void _set(bool down) => setState(() => _down = down);

  @override
  Widget build(BuildContext context) => Semantics(
        container: true,
        button: true,
        enabled: widget.onTap != null,
        selected: widget.selected,
        inMutuallyExclusiveGroup: widget.inGroup ? true : null,
        label: widget.label,
        hint: widget.hint,
        excludeSemantics: widget.label != null,
        onTap: widget.onTap,
        child: GestureDetector(
          behavior: HitTestBehavior.opaque,
          excludeFromSemantics: true,
          onTap: widget.onTap,
          onTapDown: widget.onTap == null ? null : (_) => _set(true),
          onTapUp: widget.onTap == null ? null : (_) => _set(false),
          onTapCancel: widget.onTap == null ? null : () => _set(false),
          child: ConstrainedBox(
            constraints: const BoxConstraints(minWidth: 44, minHeight: 44),
            child: AnimatedOpacity(
              opacity: widget.onTap == null ? 0.4 : (_down ? 0.7 : 1),
              duration: motion(context, _down ? 50 : 150),
              child: widget.child,
            ),
          ),
        ),
      );
}

/// Mono, upper case section label.
class Eyebrow extends StatelessWidget {
  const Eyebrow(this.text, {super.key, this.color = AppColors.muted, this.header = true});

  final String text;
  final Color color;
  final bool header;

  @override
  Widget build(BuildContext context) => Semantics(
        header: header,
        label: text,
        excludeSemantics: true,
        child: Text(text.toUpperCase(), style: AppText.eyebrow.copyWith(color: color)),
      );
}

/// 60 high, `text` fill. One per screen.
class PrimaryButton extends StatelessWidget {
  const PrimaryButton({
    super.key,
    required this.label,
    required this.onTap,
    this.fill = AppColors.text,
    this.ink = AppColors.ink,
    this.height = 60,
    this.busy = false,
  });

  final String label;
  final VoidCallback? onTap;
  final Color fill;
  final Color ink;
  final double height;
  final bool busy;

  @override
  Widget build(BuildContext context) => Pressable(
        onTap: busy ? null : onTap,
        label: label,
        child: Container(
          constraints: BoxConstraints(minHeight: height),
          alignment: Alignment.center,
          padding: const EdgeInsets.symmetric(horizontal: 24, vertical: 8),
          decoration: BoxDecoration(color: fill, borderRadius: BorderRadius.circular(999)),
          child: Text(label, textAlign: TextAlign.center, style: AppText.button.copyWith(color: ink)),
        ),
      );
}

/// A text-only action below a primary button.
class QuietButton extends StatelessWidget {
  const QuietButton({super.key, required this.label, required this.onTap, this.color = AppColors.muted});

  final String label;
  final VoidCallback? onTap;
  final Color color;

  @override
  Widget build(BuildContext context) => Pressable(
        onTap: onTap,
        label: label,
        child: Center(
          heightFactor: 1,
          child: Padding(
            padding: const EdgeInsets.symmetric(vertical: 13, horizontal: 12),
            child: Text(label,
                textAlign: TextAlign.center,
                style: AppText.secondary.copyWith(color: color, fontWeight: FontWeight.w500, height: 18 / 14)),
          ),
        ),
      );
}

/// A list row: label, optional description, value and chevron, a 1 px divider.
class AppRow extends StatelessWidget {
  const AppRow({
    super.key,
    required this.label,
    this.description,
    this.value,
    this.onTap,
    this.color = AppColors.text,
    this.divider = true,
    this.trailing,
  });

  final String label;
  final String? description;
  final String? value;
  final VoidCallback? onTap;
  final Color color;
  final bool divider;

  /// Replaces the chevron.
  final Widget? trailing;

  @override
  Widget build(BuildContext context) {
    final row = Padding(
      padding: const EdgeInsets.symmetric(vertical: 18),
      child: Row(children: <Widget>[
        Expanded(
          child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: <Widget>[
            Text(label, style: AppText.label.copyWith(color: color)),
            if (description != null)
              Padding(
                padding: const EdgeInsets.only(top: 3),
                child: Text(description!, style: AppText.secondary.copyWith(height: 18 / 14)),
              ),
          ]),
        ),
        if (value != null) ...<Widget>[
          const SizedBox(width: 12),
          // A long value wraps before it squeezes the label (SR17).
          ConstrainedBox(
            constraints: BoxConstraints(maxWidth: MediaQuery.sizeOf(context).width / 2),
            child: Text(value!,
                textAlign: TextAlign.right,
                style: AppText.label.copyWith(fontWeight: FontWeight.w400, color: AppColors.muted)),
          ),
        ],
        if (trailing != null)
          trailing!
        else if (onTap != null && color != AppColors.danger) ...<Widget>[
          const SizedBox(width: 6),
          const AppIconView(AppIcon.chevron, size: 20, color: AppColors.muted),
        ],
      ]),
    );
    return DecoratedBox(
      decoration: BoxDecoration(border: divider ? const Border(bottom: BorderSide(color: AppColors.line)) : null),
      child: onTap == null
          ? MergeSemantics(child: row)
          : Pressable(
              onTap: onTap,
              label: <String>[label, ?description, ?value].join(', '),
              child: row,
            ),
    );
  }
}

/// A row with a switch.
class SwitchRow extends StatelessWidget {
  const SwitchRow({super.key, required this.label, this.description, required this.on, required this.onChanged});

  final String label;
  final String? description;
  final bool on;
  final ValueChanged<bool> onChanged;

  @override
  Widget build(BuildContext context) => Semantics(
        container: true,
        toggled: on,
        label: label,
        hint: description,
        excludeSemantics: true,
        onTap: () => onChanged(!on),
        child: GestureDetector(
          behavior: HitTestBehavior.opaque,
          onTap: () {
            HapticFeedback.lightImpact();
            onChanged(!on);
          },
          child: Padding(
            padding: const EdgeInsets.symmetric(vertical: 16),
            child: Row(children: <Widget>[
              Expanded(
                child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: <Widget>[
                  Text(label, style: AppText.label),
                  if (description != null) Text(description!, style: AppText.secondary),
                ]),
              ),
              const SizedBox(width: 12),
              AnimatedContainer(
                duration: motion(context),
                curve: kEase,
                width: 52,
                height: 32,
                padding: const EdgeInsets.all(3),
                alignment: on ? Alignment.centerRight : Alignment.centerLeft,
                decoration: BoxDecoration(
                    color: on ? AppColors.accent : AppColors.surface2, borderRadius: BorderRadius.circular(999)),
                child: const SizedBox.square(
                    dimension: 26,
                    child: DecoratedBox(decoration: BoxDecoration(color: Colors.white, shape: BoxShape.circle))),
              ),
            ]),
          ),
        ),
      );
}

/// 112 x 92, four dots and the name. Selected: accent fill, black text.
class ModeCard extends StatelessWidget {
  const ModeCard({super.key, required this.name, required this.dots, required this.selected, required this.onTap});

  final String name;
  final List<Color> dots;
  final bool selected;
  final VoidCallback onTap;

  static const List<Color> _selectedDots = <Color>[
    AppColors.ink, AppColors.ink, AppColors.ink, Color(0x40000000),
  ];

  @override
  Widget build(BuildContext context) => SelectCard(
        name: name,
        selected: selected,
        onTap: onTap,
        width: 112,
        top: Row(mainAxisSize: MainAxisSize.min, spacing: 3, children: <Widget>[
          for (final c in selected ? _selectedDots : dots)
            Container(
                width: 8, height: 8, decoration: BoxDecoration(color: c, borderRadius: BorderRadius.circular(3))),
        ]),
      );
}

/// The card shape shared by the music modes and the idle animations.
class SelectCard extends StatelessWidget {
  const SelectCard({
    super.key,
    required this.name,
    required this.top,
    required this.selected,
    required this.onTap,
    this.width,
  });

  final String name;
  final Widget top;
  final bool selected;
  final VoidCallback onTap;
  final double? width;

  @override
  Widget build(BuildContext context) => Pressable(
        label: name,
        selected: selected,
        inGroup: true,
        onTap: () {
          if (!selected) HapticFeedback.selectionClick();
          onTap();
        },
        child: AnimatedContainer(
          duration: motion(context),
          curve: kEase,
          width: width,
          height: 92,
          padding: const EdgeInsets.all(14),
          decoration: BoxDecoration(
            color: selected ? AppColors.accent : AppColors.surface,
            borderRadius: BorderRadius.circular(18),
          ),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            mainAxisAlignment: MainAxisAlignment.spaceBetween,
            children: <Widget>[
              top,
              Flexible(
                child: FittedBox(
                  fit: BoxFit.scaleDown,
                  alignment: Alignment.bottomLeft,
                  child: Text(name,
                      style: AppText.itemTitle.copyWith(color: selected ? AppColors.ink : AppColors.text)),
                ),
              ),
            ],
          ),
        ),
      );
}

/// A 64 px circle with the palette's gradient. Selected: a 2 px ring with a 3 px gap.
class PaletteSwatch extends StatelessWidget {
  const PaletteSwatch(
      {super.key, required this.name, required this.colors, required this.selected, required this.onTap});

  final String name;
  final List<Color> colors;
  final bool selected;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) => Pressable(
        label: name,
        selected: selected,
        inGroup: true,
        onTap: () {
          if (!selected) HapticFeedback.selectionClick();
          onTap();
        },
        child: Column(mainAxisSize: MainAxisSize.min, spacing: 8, children: <Widget>[
          Container(
            width: 68,
            height: 68,
            padding: EdgeInsets.all(selected ? 3 : 0),
            decoration: BoxDecoration(
              shape: BoxShape.circle,
              border: Border.all(color: selected ? AppColors.text : Colors.transparent, width: 2),
            ),
            child: DecoratedBox(
              decoration: BoxDecoration(
                shape: BoxShape.circle,
                color: colors.length == 1 ? colors.single : null,
                gradient: colors.length == 1
                    ? null
                    : LinearGradient(begin: Alignment.topLeft, end: Alignment.bottomRight, colors: colors),
              ),
            ),
          ),
          Text(name, style: AppText.small.copyWith(color: selected ? AppColors.text : AppColors.muted)),
        ]),
      );
}

/// A dashed circle with a plus, the size of a [PaletteSwatch]: something of your own can go here.
class AddSwatch extends StatelessWidget {
  const AddSwatch({super.key, required this.label, this.name, required this.onTap});

  /// For screen readers.
  final String label;
  final String? name;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) => Pressable(
        label: label,
        onTap: onTap,
        child: Column(mainAxisSize: MainAxisSize.min, spacing: 8, children: <Widget>[
          const CustomPaint(
            painter: _DashedCircle(),
            child: SizedBox.square(dimension: 68, child: Center(child: AppIconView(AppIcon.plus, size: 20))),
          ),
          if (name case final name?) Text(name, style: AppText.small.copyWith(color: AppColors.muted)),
        ]),
      );
}

class _DashedCircle extends CustomPainter {
  const _DashedCircle();

  @override
  void paint(Canvas canvas, Size size) {
    final paint = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 1.5
      ..color = AppColors.muted;
    const dashes = 20, step = 2 * math.pi / dashes;
    for (var i = 0; i < dashes; i++) {
      canvas.drawArc((Offset.zero & size).deflate(2.75), i * step, step * 0.55, false, paint);
    }
  }

  @override
  bool shouldRepaint(_DashedCircle old) => false;
}

/// Two or more choices in a pill, for example Music / Idle.
class Segmented extends StatelessWidget {
  const Segmented({super.key, required this.labels, required this.index, required this.onChanged});

  final List<String> labels;
  final int index;
  final ValueChanged<int> onChanged;

  @override
  Widget build(BuildContext context) => Container(
        padding: const EdgeInsets.all(4),
        decoration: BoxDecoration(color: AppColors.surface, borderRadius: BorderRadius.circular(999)),
        child: Row(mainAxisSize: MainAxisSize.min, children: <Widget>[
          for (var i = 0; i < labels.length; i++)
            Pressable(
              key: Key('segment-${labels[i].toLowerCase()}'),
              label: labels[i],
              selected: i == index,
              inGroup: true,
              onTap: () {
                if (i == index) return;
                HapticFeedback.selectionClick();
                onChanged(i);
              },
              child: AnimatedContainer(
                duration: motion(context),
                curve: kEase,
                alignment: Alignment.center,
                height: 44,
                padding: const EdgeInsets.symmetric(horizontal: 16),
                decoration: BoxDecoration(
                  color: i == index ? AppColors.text : AppColors.text.withValues(alpha: 0),
                  borderRadius: BorderRadius.circular(999),
                ),
                child: Text(labels[i],
                    style: AppText.secondary.copyWith(
                        fontWeight: i == index ? FontWeight.w600 : FontWeight.w500,
                        color: i == index ? AppColors.ink : AppColors.muted)),
              ),
            ),
        ]),
      );
}

enum LinkLook { connected, reconnecting, offline }

/// A dot plus the state of the link. Tapping it while not connected looks for badges.
class LinkChip extends StatelessWidget {
  const LinkChip({super.key, required this.look, this.onTap});

  final LinkLook look;
  final VoidCallback? onTap;

  @override
  Widget build(BuildContext context) {
    final (text, dot) = switch (look) {
      LinkLook.connected => ('Connected', AppColors.ok),
      LinkLook.reconnecting => ('Reconnecting…', AppColors.accent),
      LinkLook.offline => ('Offline', AppColors.muted),
    };
    final chip = Container(
      padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 7),
      decoration: BoxDecoration(color: AppColors.surface, borderRadius: BorderRadius.circular(999)),
      child: Row(mainAxisSize: MainAxisSize.min, spacing: 8, children: <Widget>[
        AnimatedContainer(
            duration: motion(context),
            width: 8,
            height: 8,
            decoration: BoxDecoration(color: dot, shape: BoxShape.circle)),
        Text(text, style: AppText.small),
      ]),
    );
    if (onTap == null) return Semantics(container: true, liveRegion: true, child: chip);
    return Pressable(
      label: text,
      hint: 'Looks for badges nearby',
      onTap: onTap,
      child: Center(widthFactor: 1, heightFactor: 1, child: chip),
    );
  }
}

/// The only large area of accent, shown only when an update is available.
class UpdateCard extends StatelessWidget {
  const UpdateCard({super.key, required this.title, required this.body, required this.onUpdate});

  final String title;
  final String body;
  final VoidCallback? onUpdate;

  @override
  Widget build(BuildContext context) => Container(
        padding: const EdgeInsets.all(20),
        decoration: BoxDecoration(color: AppColors.accent, borderRadius: BorderRadius.circular(24)),
        child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: <Widget>[
          const Eyebrow('Update ready', color: AppColors.ink),
          const SizedBox(height: 6),
          Text(title, style: AppText.cardTitle.copyWith(color: AppColors.ink)),
          const SizedBox(height: 6),
          Text(body, style: AppText.body.copyWith(fontSize: 15, height: 21 / 15, color: AppColors.ink)),
          const SizedBox(height: 18),
          PrimaryButton(
              key: const Key('ota-update-button'),
              label: 'Update now',
              onTap: onUpdate,
              fill: AppColors.ink,
              ink: AppColors.text,
              height: 52),
        ]),
      );
}

/// Live, Studio, Device.
class AppTabBar extends StatelessWidget {
  const AppTabBar({super.key, required this.index, required this.onChanged});

  final int index;
  final ValueChanged<int> onChanged;

  static const List<(String, AppIcon)> tabs = <(String, AppIcon)>[
    ('Live', AppIcon.live),
    ('Studio', AppIcon.studio),
    ('Device', AppIcon.device),
  ];

  @override
  Widget build(BuildContext context) => DecoratedBox(
        decoration: const BoxDecoration(color: AppColors.bg, border: Border(top: BorderSide(color: AppColors.line))),
        child: SafeArea(
          top: false,
          child: Padding(
            padding: const EdgeInsets.fromLTRB(44, 14, 44, 4),
            child: Row(mainAxisAlignment: MainAxisAlignment.spaceBetween, children: <Widget>[
              for (var i = 0; i < tabs.length; i++) _tab(context, i),
            ]),
          ),
        ),
      );

  Widget _tab(BuildContext context, int i) {
    final (name, icon) = tabs[i];
    final active = i == index;
    final color = active ? AppColors.accent : AppColors.muted;
    return Pressable(
      key: Key('tab-${name.toLowerCase()}'),
      label: '$name, tab ${i + 1} of ${tabs.length}',
      selected: active,
      inGroup: true,
      onTap: () => onChanged(i),
      child: SizedBox(
        width: 72,
        child: Column(mainAxisSize: MainAxisSize.min, spacing: 6, children: <Widget>[
          AppIconView(icon, color: color),
          Text(name,
              style: AppText.small.copyWith(
                  fontSize: 12, height: 16 / 12, color: color, fontWeight: active ? FontWeight.w600 : FontWeight.w500)),
        ]),
      ),
    );
  }
}

/// A page pushed from the Device tab: a back button, a display title, a scrolling body.
class SubPage extends StatelessWidget {
  const SubPage({super.key, required this.title, this.intro, required this.children, this.canPop = true});

  final String title;
  final String? intro;
  final List<Widget> children;
  final bool canPop;

  @override
  Widget build(BuildContext context) => Scaffold(
        body: SafeArea(
          child: ReadableWidth(
            child: ListView(padding: const EdgeInsets.fromLTRB(kSide, 4, kSide, 32), children: <Widget>[
              SizedBox(
                height: 44,
                child: canPop
                    ? Align(
                        alignment: Alignment.centerLeft,
                        child: Transform.translate(
                          offset: const Offset(-12, 0),
                          child: Pressable(
                            key: const Key('back-button'),
                            label: 'Back',
                            onTap: () => Navigator.of(context).maybePop(),
                            child: const SizedBox.square(
                                dimension: 44, child: Center(child: AppIconView(AppIcon.back))),
                          ),
                        ),
                      )
                    : null,
              ),
              const SizedBox(height: 12),
              Semantics(header: true, child: Text(title, style: AppText.display)),
              if (intro != null)
                Padding(
                  padding: const EdgeInsets.only(top: 14),
                  child: Text(intro!, style: AppText.body.copyWith(color: AppColors.muted)),
                ),
              ...children,
            ]),
          ),
        ),
      );
}

/// Keeps lines and controls to a phone's width on tablets.
class ReadableWidth extends StatelessWidget {
  const ReadableWidth({super.key, required this.child});

  final Widget child;

  @override
  Widget build(BuildContext context) => Align(
        alignment: Alignment.topCenter,
        child: ConstrainedBox(constraints: const BoxConstraints(maxWidth: 520), child: child),
      );
}

/// Asks before something that cannot be undone. True when confirmed.
Future<bool> confirmSheet(
  BuildContext context, {
  required String title,
  required String message,
  required String confirmLabel,
  bool danger = false,
}) async =>
    await showModalBottomSheet<bool>(
      context: context,
      isScrollControlled: true,
      builder: (context) => SafeArea(
        child: SingleChildScrollView(
          padding: const EdgeInsets.fromLTRB(kSide, 0, kSide, 16),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: <Widget>[
              Semantics(header: true, child: Text(title, style: AppText.cardTitle)),
              const SizedBox(height: 8),
              Text(message, style: AppText.body.copyWith(color: AppColors.muted)),
              const SizedBox(height: 24),
              PrimaryButton(
                key: const Key('dialog-confirm'),
                label: confirmLabel,
                fill: danger ? AppColors.surface2 : AppColors.text,
                ink: danger ? AppColors.danger : AppColors.ink,
                onTap: () => Navigator.of(context).pop(true),
              ),
              const SizedBox(height: 4),
              QuietButton(
                  key: const Key('dialog-cancel'),
                  label: 'Cancel',
                  onTap: () => Navigator.of(context).pop(false)),
            ],
          ),
        ),
      ),
    ) ??
    false;

void showMessage(BuildContext context, String text) {
  ScaffoldMessenger.of(context)
    ..hideCurrentSnackBar()
    ..showSnackBar(SnackBar(content: Text(text)));
}
