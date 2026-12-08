// CRT filtresi - GNOME Shell eklentisi (GNOME 45+, Wayland)
//
// Wayland'de bir uygulama ekranı yakalayıp her şeyin üstüne tıklamaları geçiren bir pencere koyamaz;
// bunu sadece derleyici (GNOME Shell) yapabilir. Bu eklenti macOS/Windows sürümlerindeki shader'ın
// aynısını masaüstünün tamamına (Main.uiGroup) efekt olarak uygular.
//
// Ayarlar ~/.config/crt/settings.ini dosyasından okunur (CRT uygulaması yazar), değişince anında uygulanır.
// X11 oturumunda hiçbir şey yapmaz: orada CRT uygulaması kendi kaplamasıyla çalışır (çift filtre olmasın).
import GObject from 'gi://GObject';
import GLib from 'gi://GLib';
import Gio from 'gi://Gio';
import Clutter from 'gi://Clutter';
import Meta from 'gi://Meta';
import Shell from 'gi://Shell';
import St from 'gi://St';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as PanelMenu from 'resource:///org/gnome/shell/ui/panelMenu.js';
import * as PopupMenu from 'resource:///org/gnome/shell/ui/popupMenu.js';
import * as Magnifier from 'resource:///org/gnome/shell/ui/magnifier.js';

// GNOME 45-47: Shell.SnippetHook, 48+: Cogl.SnippetHook. Değer ikisinde de aynı (COGL_SNIPPET_HOOK_FRAGMENT)
const FRAGMENT_HOOK = Shell.SnippetHook?.FRAGMENT ?? 2048;

const PRESETS = ['Hafif', 'Standart TV', 'Atari Salonu', 'Eski Bozuk TV', 'Yeşil Fosfor Monitör', 'Kehribar Monitör'];
const TINTS = [[0.25, 1.0, 0.35], [1.0, 0.68, 0.15], [0.92, 0.95, 1.0]];
const FLOAT_KEYS = ['curvature', 'scanline', 'mask', 'pixelSize', 'flicker', 'vignette', 'chroma', 'bloom',
    'noise', 'brightness', 'saturation', 'rollBand', 'cornerRadius', 'mono', 'jitter', 'flickerSpeed'];
const DEFAULTS = {
    curvature: 0.35, scanline: 0.45, mask: 0.30, pixelSize: 1, flicker: 0.30, vignette: 0.45, chroma: 0.30,
    bloom: 0.30, noise: 0.15, brightness: 1.10, saturation: 1.05, rollBand: 0.25, cornerRadius: 0.45, mono: 0,
    tint: 0, jitter: 0, flickerSpeed: 12, warp: 1, fps30: 0, enabled: 0,
};
const MAX_MONITORS = 4;

let coreSource = '';   // crt_core.glsl, efekt sınıfının ilk örneğinden önce yüklenir

const DECLARATIONS = () => `
uniform float time, scale, curvature, scanline, mask, pixelSize, flicker, vignette, chroma, bloom;
uniform float noise, brightness, saturation, rollBand, cornerRadius, mono, tintR, tintG, tintB;
uniform float jitter, flickerSpeed, warp;
uniform vec2 stageSize;
uniform vec4 mon0, mon1, mon2, mon3;
uniform float monCount;
vec4 g_mon;
#define CRT_SAMPLE(uv) texture2D(cogl_sampler0, (g_mon.xy + (uv) * g_mon.zw) / stageSize).rgb
bool crt_inside(vec2 p, vec4 r) { return p.x >= r.x && p.y >= r.y && p.x < r.x + r.z && p.y < r.y + r.w; }
${coreSource}
`;

// Doku koordinatı sol üst orijinli; monitör dikdörtgenleri fiziksel piksel
const CODE = `
vec2 px = cogl_tex_coord_in[0].xy * stageSize;
g_mon = mon0;
if (monCount > 1.5 && crt_inside(px, mon1)) g_mon = mon1;
if (monCount > 2.5 && crt_inside(px, mon2)) g_mon = mon2;
if (monCount > 3.5 && crt_inside(px, mon3)) g_mon = mon3;
cogl_color_out = crt_main(px - g_mon.xy, g_mon.zw, time);
`;

const CRTEffect = GObject.registerClass(
class CRTEffect extends Shell.GLSLEffect {
    _init(owner) {
        super._init();
        this._owner = owner;
        this._loc = {};
    }

    vfunc_build_pipeline() {
        this.add_glsl_snippet(FRAGMENT_HOOK, DECLARATIONS(), CODE, false);
    }

    _set(name, values) {
        let loc = this._loc[name];
        if (loc === undefined)
            loc = this._loc[name] = this.get_uniform_location(name);
        if (loc >= 0)
            this.set_uniform_float(loc, values.length, values);
    }

    vfunc_paint_target(node, paintContext) {
        this._owner._applyUniforms(this);
        super.vfunc_paint_target(node, paintContext);
    }
});

// Magnifier'ın imleç içeriği dışa açık değilse aynısını burada yapıyoruz
const OwnSpriteContent = GObject.registerClass({
    Implements: [Clutter.Content],
}, class OwnSpriteContent extends GObject.Object {
    _init() {
        super._init();
        this._texture = null;
    }

    vfunc_get_preferred_size() {
        if (!this._texture)
            return [false, 0, 0];
        return [true, this._texture.get_width(), this._texture.get_height()];
    }

    vfunc_paint_content(actor, node, _paintContext) {
        if (!this._texture)
            return;
        const [minFilter, magFilter] = actor.get_content_scaling_filters();
        const textureNode = new Clutter.TextureNode(this._texture, null, minFilter, magFilter);
        textureNode.set_name('CRT imleci');
        node.add_child(textureNode);
        textureNode.add_rectangle(actor.get_content_box());
    }

    get texture() {
        return this._texture;
    }

    set texture(t) {
        if (this._texture === t)
            return;
        this._texture = t;
        this.invalidate();
    }
});

export default class CRTExtension extends Extension {
    enable() {
        this._params = {...DEFAULTS};
        this._active = false;
        this._wayland = Meta.is_wayland_compositor();
        this._startTime = GLib.get_monotonic_time();
        this._settingsFile = Gio.File.new_for_path(GLib.build_filenamev([GLib.get_user_config_dir(), 'crt', 'settings.ini']));

        try {
            const [, bytes] = Gio.File.new_for_path(GLib.build_filenamev([this.path, 'crt_core.glsl'])).load_contents(null);
            coreSource = new TextDecoder().decode(bytes);
        } catch (e) {
            console.error(`CRT: crt_core.glsl okunamadı: ${e}`);
            return;
        }

        // X11 oturumunda CRT uygulaması kendisi çiziyor; burada hiçbir şey yapma
        if (!this._wayland)
            return;

        this._loadSettings();
        this._monitor = this._settingsFile.get_parent().monitor_directory(Gio.FileMonitorFlags.WATCH_MOVES, null);
        this._monitorId = this._monitor.connect('changed', (_m, file, other) => {
            const names = [file?.get_basename(), other?.get_basename()];
            if (!names.includes('settings.ini'))
                return;
            if (this._reloadId)
                GLib.source_remove(this._reloadId);
            this._reloadId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 30, () => {
                this._reloadId = 0;
                this._loadSettings();
                this._update();
                return GLib.SOURCE_REMOVE;
            });
        });

        Main.wm.addKeybinding('toggle-crt', this.getSettings(), Meta.KeyBindingFlags.NONE,
            Shell.ActionMode.ALL, () => this._writeEnabled(!this._params.enabled));

        this._buildIndicator();
        this._monitorsId = Main.layoutManager.connect('monitors-changed', () => this._updateMonitors());
        this._update();
    }

    disable() {
        this._deactivate();
        if (this._reloadId) {
            GLib.source_remove(this._reloadId);
            this._reloadId = 0;
        }
        if (this._monitor) {
            this._monitor.disconnect(this._monitorId);
            this._monitor.cancel();
            this._monitor = null;
        }
        if (this._monitorsId) {
            Main.layoutManager.disconnect(this._monitorsId);
            this._monitorsId = 0;
        }
        if (this._wayland)
            Main.wm.removeKeybinding('toggle-crt');
        this._indicator?.destroy();
        this._indicator = null;
        this._params = null;
    }

    // --- Ayar dosyası ---------------------------------------------------------------------------
    _loadSettings() {
        const p = {...DEFAULTS};
        try {
            const [, bytes] = this._settingsFile.load_contents(null);
            for (const line of new TextDecoder().decode(bytes).split('\n')) {
                const eq = line.indexOf('=');
                if (eq < 0)
                    continue;
                const key = line.slice(0, eq).trim();
                const val = parseFloat(line.slice(eq + 1));
                if (key in p && Number.isFinite(val))
                    p[key] = val;
            }
        } catch (e) {
            // Dosya henüz yok: varsayılanlar, filtre kapalı
        }
        this._params = p;
        this._switch?.setToggleState(!!p.enabled);
    }

    _writeEnabled(on) {
        // Diğer satırlara dokunmadan sadece enabled= satırını değiştir
        let text = '';
        try {
            const [, bytes] = this._settingsFile.load_contents(null);
            text = new TextDecoder().decode(bytes);
        } catch (e) {
            text = '[crt]\n';
        }
        if (/^enabled=.*$/m.test(text))
            text = text.replace(/^enabled=.*$/m, `enabled=${on ? 1 : 0}`);
        else
            text += `${text.endsWith('\n') ? '' : '\n'}enabled=${on ? 1 : 0}\n`;
        try {
            this._settingsFile.get_parent().make_directory_with_parents(null);
        } catch (e) {
            // zaten var
        }
        this._settingsFile.replace_contents(new TextEncoder().encode(text), null, false,
            Gio.FileCreateFlags.NONE, null);
        // İzleyici zaten yeniden okuyacak ama düğme hemen tepki versin
        this._params.enabled = on ? 1 : 0;
        this._update();
    }

    // --- Panel menüsü (macOS menü çubuğu / Windows tepsi menüsünün karşılığı) ---------------------
    _buildIndicator() {
        this._indicator = new PanelMenu.Button(0.0, 'CRT', false);
        this._indicator.add_child(new St.Icon({icon_name: 'video-display-symbolic', style_class: 'system-status-icon'}));

        this._switch = new PopupMenu.PopupSwitchMenuItem('CRT Filtresi', !!this._params.enabled);
        this._switch.connect('toggled', (_item, state) => this._writeEnabled(state));
        this._indicator.menu.addMenuItem(this._switch);
        const hint = new PopupMenu.PopupMenuItem('Ctrl+Alt+Shift+C', {reactive: false});
        hint.label.add_style_class_name('dim-label');
        this._indicator.menu.addMenuItem(hint);
        this._indicator.menu.addMenuItem(new PopupMenu.PopupSeparatorMenuItem());

        const presets = new PopupMenu.PopupSubMenuMenuItem('Hazır Ayarlar');
        PRESETS.forEach((name, i) => presets.menu.addAction(name, () => this._runApp(['--preset', `${i}`])));
        this._indicator.menu.addMenuItem(presets);
        this._indicator.menu.addAction('Ayarlar…', () => this._runApp(['--settings']));

        Main.panel.addToStatusArea(this.uuid, this._indicator);
    }

    _runApp(args) {
        const local = GLib.build_filenamev([GLib.get_home_dir(), '.local', 'bin', 'crt']);
        const exe = GLib.file_test(local, GLib.FileTest.IS_EXECUTABLE) ? local : 'crt';
        try {
            GLib.spawn_async(null, [exe, ...args], null, GLib.SpawnFlags.SEARCH_PATH, null);
        } catch (e) {
            Main.notifyError('CRT', `CRT uygulaması başlatılamadı: ${e.message}`);
        }
    }

    // --- Efekt -----------------------------------------------------------------------------------
    _update() {
        if (!this._params)
            return;
        const want = !!this._params.enabled;
        if (want && !this._active)
            this._activate();
        else if (!want && this._active)
            this._deactivate();
        if (this._active) {
            this._updateCursor();
            this._updateAnimation();
            this._effect.queue_repaint();
        }
    }

    _activate() {
        this._effect = new CRTEffect(this);
        this._updateMonitors();
        Main.layoutManager.uiGroup.add_effect_with_name('crt-filter', this._effect);
        // Tam ekran pencereler (oyun, video) derleyiciyi atlarsa filtre kaybolur: atlamayı kapat
        if (global.compositor?.disable_unredirect)
            global.compositor.disable_unredirect();
        else
            Meta.disable_unredirect_for_display(global.display);
        this._active = true;
    }

    _deactivate() {
        if (!this._active)
            return;
        this._setSoftwareCursor(false);
        if (this._animId) {
            GLib.source_remove(this._animId);
            this._animId = 0;
        }
        Main.layoutManager.uiGroup.remove_effect_by_name('crt-filter');
        this._effect = null;
        if (global.compositor?.enable_unredirect)
            global.compositor.enable_unredirect();
        else
            Meta.enable_unredirect_for_display(global.display);
        this._active = false;
    }

    _updateMonitors() {
        const scale = Math.max(1, ...Main.layoutManager.monitors.map(m => m.geometry_scale ?? 1));
        this._resScale = scale;
        this._effect?.queue_repaint();
    }

    _updateAnimation() {
        const p = this._params;
        const animated = p.flicker > 0.001 || p.noise > 0.001 || p.rollBand > 0.001 || p.jitter > 0.001;
        const interval = p.fps30 ? 33 : 16;
        if (this._animId && (!animated || this._animInterval !== interval)) {
            GLib.source_remove(this._animId);
            this._animId = 0;
        }
        if (animated && !this._animId) {
            this._animInterval = interval;
            this._animId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, interval, () => {
                this._effect?.queue_repaint();
                return GLib.SOURCE_CONTINUE;
            });
        }
    }

    _applyUniforms(e) {
        const p = this._params;
        const s = this._resScale ?? 1;
        const tint = TINTS[Math.max(0, Math.min(2, Math.round(p.tint)))];
        e._set('time', [(GLib.get_monotonic_time() - this._startTime) / 1e6]);
        e._set('scale', [s]);
        for (const k of FLOAT_KEYS)
            e._set(k, [k === 'pixelSize' ? p[k] * s : p[k]]);
        e._set('tintR', [tint[0]]);
        e._set('tintG', [tint[1]]);
        e._set('tintB', [tint[2]]);
        // Yazılım imleci kurulamadıysa bükme yapma: imleç gerçek yerinde, içerik de öyle kalsın
        e._set('warp', [p.warp && this._sprite ? 1 : 0]);
        e._set('stageSize', [global.stage.width * s, global.stage.height * s]);
        const mons = Main.layoutManager.monitors.slice(0, MAX_MONITORS);
        e._set('monCount', [mons.length]);
        for (let i = 0; i < MAX_MONITORS; i++) {
            const m = mons[i] ?? mons[0];
            e._set(`mon${i}`, [m.x * s, m.y * s, m.width * s, m.height * s]);
        }
    }

    // --- Yazılım imleci ---------------------------------------------------------------------------
    // Görüntü bükülünce gerçek imleç ile ekranda gördüğün içerik ayrışır. Gerçek imleci gizleyip
    // imlecin kopyasını masaüstünün içine koyuyoruz; efekt onu da içerikle birlikte büküyor.
    _updateCursor() {
        this._setSoftwareCursor(!!this._params.warp);
    }

    _setSoftwareCursor(on) {
        if (on === !!this._sprite)
            return;
        const tracker = global.backend.get_cursor_tracker();
        if (on) {
            try {
                const ContentClass = Magnifier.MouseSpriteContent ?? OwnSpriteContent;
                this._spriteContent = new ContentClass();
                this._sprite = new Clutter.Actor({content: this._spriteContent, reactive: false});
                Main.layoutManager.uiGroup.add_child(this._sprite);
                this._tracker = tracker;
                tracker.track_position?.();
                this._cursorChangedId = tracker.connect('cursor-changed', () => this._updateSprite());
                this._positionId = tracker.connect('position-invalidated', () => this._updateSpritePosition());
                this._updateSprite();
                if (tracker.inhibit_cursor_visibility)
                    tracker.inhibit_cursor_visibility();   // GNOME 47+
                else
                    tracker.set_pointer_visible(false);
            } catch (e) {
                console.error(`CRT: yazılım imleci kurulamadı, bükme kapalı: ${e}`);
                this._removeSprite();
            }
        } else {
            this._removeSprite();
        }
        this._effect?.queue_repaint();
    }

    _removeSprite() {
        const tracker = this._tracker;
        if (tracker) {
            if (this._cursorChangedId)
                tracker.disconnect(this._cursorChangedId);
            if (this._positionId)
                tracker.disconnect(this._positionId);
            tracker.untrack_position?.();
            if (this._sprite) {
                if (tracker.uninhibit_cursor_visibility)
                    tracker.uninhibit_cursor_visibility();
                else
                    tracker.set_pointer_visible(true);
            }
        }
        this._cursorChangedId = this._positionId = 0;
        this._tracker = null;
        this._sprite?.destroy();
        this._sprite = null;
        this._spriteContent = null;
    }

    _updateSprite() {
        if (!this._sprite)
            return;
        const texture = this._tracker.get_sprite();
        this._spriteContent.texture = texture;
        if (texture) {
            const scale = this._tracker.get_scale?.() ?? 1;
            this._sprite.set_size(texture.get_width() / scale, texture.get_height() / scale);
            this._sprite.show();
        } else {
            this._sprite.hide();   // uygulama imleci gizlemiş (video, oyun)
        }
        this._updateSpritePosition();
    }

    _updateSpritePosition() {
        if (!this._sprite)
            return;
        const [x, y] = global.get_pointer();
        const [hx, hy] = this._tracker.get_hot();
        const scale = this._tracker.get_scale?.() ?? 1;
        this._sprite.set_position(x - hx / scale, y - hy / scale);
        // Her zaman en üstte (menüler, bildirimler sonradan eklenir)
        const parent = this._sprite.get_parent();
        if (parent && parent.get_last_child() !== this._sprite)
            parent.set_child_above_sibling(this._sprite, null);
    }
}
