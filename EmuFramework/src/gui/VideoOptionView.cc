/*  This file is part of EmuFramework.

	Imagine is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Imagine is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with EmuFramework.  If not, see <http://www.gnu.org/licenses/> */

#include <emuframework/VideoOptionView.hh>
#include <emuframework/EmuApp.hh>
#include <emuframework/viewUtils.hh>
#include "PlaceVideoView.hh"
import imagine;

namespace EmuEx
{

[[maybe_unused]] constexpr SystemLogger log{"VideoOptionView"};

static const char *autoWindowPixelFormatStr(ApplicationContext ctx)
{
	return ctx.defaultWindowPixelFormat() == PixelFmtRGB565 ? "RGB565" : "RGBA8888";
}

constexpr uint16_t pack(Gfx::DrawableConfig c)
{
	return to_underlying(c.pixelFormat.id) | to_underlying(c.colorSpace) << sizeof(c.colorSpace) * 8;
}

constexpr Gfx::DrawableConfig unpackDrawableConfig(uint16_t c)
{
	return {PixelFormatId(c & 0xFF), Gfx::ColorSpace(c >> sizeof(Gfx::DrawableConfig::colorSpace) * 8)};
}

VideoOptionView::VideoOptionView(ViewAttachParams attach, EmuVideoLayer &videoLayer_, bool customMenu):
	TableView{"视频选项", attach, item},
	videoLayer{videoLayer_},
	textureBufferModeItem
	{
		[&]
		{
			decltype(textureBufferModeItem) items;
			items.emplace_back("自动（设置最佳模式）", attach, [this](View &view)
			{
				app().textureBufferMode = Gfx::TextureBufferMode::DEFAULT;
				auto defaultMode = renderer().evalTextureBufferMode();
				emuVideo().setTextureBufferMode(system(), defaultMode);
				textureBufferMode.setSelected(MenuId{defaultMode});
				view.dismiss();
				return false;
			}, MenuItem::Config{.id = 0});
			for(auto desc: renderer().textureBufferModes())
			{
				items.emplace_back(desc.name, attach, [this](MenuItem &item)
				{
					app().textureBufferMode = Gfx::TextureBufferMode(item.id.val);
					emuVideo().setTextureBufferMode(system(), Gfx::TextureBufferMode(item.id.val));
				}, MenuItem::Config{.id = desc.mode});
			}
			return items;
		}()
	},
	textureBufferMode
	{
		"GPU 复制模式", attach,
		MenuId{renderer().evalTextureBufferMode(app().textureBufferMode)},
		textureBufferModeItem
	},
	aspectRatioItem
	{
		[&]()
		{
			StaticArrayList<TextMenuItem, maxAspectRatioItems> aspectRatioItems;
			aspectRatioItems.emplace_back(AppMeta::aspectRatioInfo.name, attach, [this](TextMenuItem& item)
			{
				app().setVideoAspectRatio(std::bit_cast<float>(item.id));
			}, MenuItem::Config{.id = std::bit_cast<MenuId>(AppMeta::aspectRatioInfo.aspect.ratio<float>())});
			aspectRatioItems.emplace_back("1:1", attach, [this]()
			{
				app().setVideoAspectRatio(1);
			}, MenuItem::Config{.id = std::bit_cast<MenuId>(1.f)});
			if(AppMeta::hasRectangularPixels)
			{
				aspectRatioItems.emplace_back("方形像素", attach, [this]()
				{
					app().setVideoAspectRatio(-1);
				}, MenuItem::Config{.id = std::bit_cast<MenuId>(-1.f)});
			}
			aspectRatioItems.emplace_back("填充屏幕", attach, [this]()
			{
				app().setVideoAspectRatio(0);
			}, MenuItem::Config{.id = 0});
			aspectRatioItems.emplace_back("自定义", attach, [this](const Input::Event &e)
			{
				pushAndShowNewCollectValueInputView<std::pair<float, float>>(attachParams(), e,
					"输入小数或分数", "",
					[this](CollectTextInputView&, auto val)
					{
						float ratio = val.first / val.second;
						if(app().setVideoAspectRatio(ratio))
						{
							aspectRatio.setSelected(std::bit_cast<MenuId>(ratio), *this);
							dismissPrevious();
							return true;
						}
						else
						{
							app().postErrorMessage("值超出范围");
							return false;
						}
					});
				return false;
			}, MenuItem::Config{.id = defaultMenuId});
			return aspectRatioItems;
		}()
	},
	aspectRatio
	{
		"宽高比", attach,
		std::bit_cast<MenuId>(app().videoAspectRatio()),
		aspectRatioItem,
		{
			.onSetDisplayString = [this](auto idx, Gfx::Text &t)
			{
				if(idx == aspectRatioItem.size() - 1)
				{
					t.resetString(std::format("{:g}", app().videoAspectRatio()));
					return true;
				}
				return false;
			}
		},
	},
	contentScaleItems
	{
		{"100%",                  attach, {.id = 100}},
		{"90%",                   attach, {.id = 90}},
		{"80%",                   attach, {.id = 80}},
		{"仅整数",          attach, {.id = optionContentScaleIntegerOnly}},
		{"仅整数（高度）", attach, {.id = optionContentScaleIntegerOnlyY}},
		{"自定义", attach,
			[this](const Input::Event &e)
			{
				pushAndShowNewCollectValueRangeInputView<int, 10, 200>(attachParams(), e, "输入 10 到 200", "",
					[this](CollectTextInputView &, auto val)
					{
						app().setContentScale(val);
						contentScale.setSelected(MenuId{val}, *this);
						dismissPrevious();
						return true;
					});
				return false;
			}, {.id = defaultMenuId}
		},
	},
	contentScale
	{
		"画面缩放", attach,
		MenuId{videoLayer_.scale},
		contentScaleItems,
		{
			.onSetDisplayString = [this](auto, Gfx::Text& t)
			{
				if(videoLayer.scale <= 200)
				{
					t.resetString(std::format("{}%", videoLayer.scale.value()));
					return true;
				}
				return false;
			},
			.defaultItemOnSelect = [this](TextMenuItem &item) { app().setContentScale(item.id); }
		},
	},
	menuScaleItems
	{
		{"100%", attach, {.id = 100}},
		{"95%", attach,  {.id = 95}},
		{"90%", attach,  {.id = 90}},
		{"自定义", attach,
			[this](const Input::Event &e)
			{
				pushAndShowNewCollectValueRangeInputView<int, 50, 100>(attachParams(), e, "输入 50 到 100", "",
					[this](CollectTextInputView &, auto val)
					{
						app().setMenuScale(val);
						menuScale.setSelected(MenuId{val}, *this);
						dismissPrevious();
						return true;
					});
				return false;
			}, {.id = defaultMenuId}
		},
	},
	menuScale
	{
		"菜单缩放", attach,
		MenuId{app().menuScale},
		menuScaleItems,
		{
			.onSetDisplayString = [this](auto, Gfx::Text& t)
			{
				t.resetString(std::format("{}%", app().menuScale.value()));
				return true;
			},
			.defaultItemOnSelect = [this](TextMenuItem &item) { app().setMenuScale(item.id); }
		},
	},
	contentRotationItem
	{
		{"自动",        attach, {.id = Rotation::ANY}},
		{"标准",    attach, {.id = Rotation::UP}},
		{"右转 90°",   attach, {.id = Rotation::RIGHT}},
		{"上下颠倒",   attach, {.id = Rotation::DOWN}},
		{"左转 90°",   attach, {.id = Rotation::LEFT}},
	},
	contentRotation
	{
		"画面旋转", attach,
		MenuId{app().contentRotation.value()},
		contentRotationItem,
		{
			.defaultItemOnSelect = [this](TextMenuItem &item) { app().setContentRotation(Rotation(item.id.val)); }
		},
	},
	placeVideo
	{
		"设置视频位置", attach,
		[this](const Input::Event &e)
		{
			if(!system().hasContent())
				return;
			pushAndShowModal(makeView<PlaceVideoView>(videoLayer, app().defaultVController()), e);
		}
	},
	imgFilter
	{
		"图像插值", attach,
		videoLayer_.usingLinearFilter(),
		"无", "线性",
		[this](BoolMenuItem &item)
		{
			videoLayer.setLinearFilter(item.flipBoolValue(*this));
			app().viewController().postDrawToEmuWindows();
		}
	},
	imgEffectItem
	{
		{"关", attach, {.id = ImageEffectId::DIRECT}},
		{"hq2x", attach, {.id = ImageEffectId::HQ2X}},
		{"Scale2x", attach, {.id = ImageEffectId::SCALE2X}},
		{"xBR 2倍", attach, {.id = ImageEffectId::XBR}},
		{"xBR-lv2（任意倍率）", attach, {.id = ImageEffectId::XBR_LV2}},
		{"Super-xBR（超分辨率）", attach, {.id = ImageEffectId::SUPER_XBR}},
		{"SABR", attach, {.id = ImageEffectId::SABR}},
		{"DDT（三角插值）", attach, {.id = ImageEffectId::DDT}},
		{"4xHQ（平滑）", attach, {.id = ImageEffectId::HQ4X_SMOOTH}},
		{"AA 4.0（抗锯齿）", attach, {.id = ImageEffectId::AA}},
		{"FXAA（快速抗锯齿）", attach, {.id = ImageEffectId::FXAA}},
		{"Quilez（柔边）", attach, {.id = ImageEffectId::QUILEZ}},
		{"双三次（Mitchell）", attach, {.id = ImageEffectId::BICUBIC}},
		{"双三次（Catmull-Rom 锐利）", attach, {.id = ImageEffectId::CATMULL_ROM}},
		{"双三次（B-Spline 柔和）", attach, {.id = ImageEffectId::B_SPLINE}},
		{"双三次（Hermite）", attach, {.id = ImageEffectId::HERMITE}},
		{"Pixellate（均匀像素）", attach, {.id = ImageEffectId::PIXELLATE}},
		{"预缩放 2倍", attach, {.id = ImageEffectId::PRESCALE2X}},
		{"预缩放 3倍", attach, {.id = ImageEffectId::PRESCALE3X}},
		{"预缩放 4倍", attach, {.id = ImageEffectId::PRESCALE4X}},
		{"锐利双线性", attach, {.id = ImageEffectId::SHARP_BILINEAR}},
		{"CRT 电视（圆点荧光）", attach, {.id = ImageEffectId::CRT_TV}},
		{"CRT 电视（柔和明亮）", attach, {.id = ImageEffectId::CRT_TV_SOFT}},
		{"CRT 电视（锐利点阵）", attach, {.id = ImageEffectId::CRT_TV_SHARP}},
		{"CRT 电视（曲面辉光 / 扫描线）", attach, {.id = ImageEffectId::CRT_TV_CURVED}},
		{"CRT 电视（平面辉光 / 扫描线）", attach, {.id = ImageEffectId::CRT_TV_CURVED_FLAT}},
		{"CRT 扫描线（轻量）", attach, {.id = ImageEffectId::CRT_SCANLINES}},
		{"CRT Lottes（曲面 / 辉光）", attach, {.id = ImageEffectId::CRT_LOTTES}},
		{"CRT Lottes（平面 / 辉光）", attach, {.id = ImageEffectId::CRT_LOTTES_FLAT_BLOOM}},
		{"CRT Lottes（快速 / 平面）", attach, {.id = ImageEffectId::CRT_LOTTES_FAST}},
		{"CRT Lottes 2018", attach, {.id = ImageEffectId::CRT_LOTTES_2018}},
		{"CRT-Geom（平面）", attach, {.id = ImageEffectId::CRT_GEOM}},
		{"CRT-Geom（曲面）", attach, {.id = ImageEffectId::CRT_GEOM_CURVED}},
		{"CRT Hyllian", attach, {.id = ImageEffectId::CRT_HYLLIAN}},
		{"CRT NewPixie（余晖 / 重影）", attach, {.id = ImageEffectId::CRT_NEWPIXIE}},
		{"CRT NewPixie（带电视边框）", attach, {.id = ImageEffectId::CRT_NEWPIXIE_FRAME}},
		{"扫描线（Dolphin）", attach, {.id = ImageEffectId::SCANLINES_DOLPHIN}},
		{"扫描线（正弦）", attach, {.id = ImageEffectId::SCANLINES_ABS}},
		{"Dot（柔和点阵）", attach, {.id = ImageEffectId::DOT}},
		{"Dot 十字（明亮点阵）", attach, {.id = ImageEffectId::DOT_CROSS}},
		{"Dot 对角（暗调点阵）", attach, {.id = ImageEffectId::DOT_DIAGONAL}},
		{"Dot Clear（荧光点）", attach, {.id = ImageEffectId::DOT_CLEAR}},
		{"光栅掩膜（街机 CRT）", attach, {.id = ImageEffectId::APERTURE_GRILLE}},
		{"槽状掩膜（电视 CRT）", attach, {.id = ImageEffectId::SLOT_MASK}},
		// LCD 网格和像素网格只在「叠加效果」里：它们是不随画面内容变化的固定
		// 网格，叠加层按屏幕像素铺贴，比在 3x/4x 渲染目标里画完再缩放要清晰。
		{"zfast LCD（液晶网格）", attach, {.id = ImageEffectId::ZFAST_LCD}},
		{"LCD1x（液晶扫描线）", attach, {.id = ImageEffectId::LCD1X}},
		{"复合视频（色散）", attach, {.id = ImageEffectId::COMPOSITE}},
		{"NTSC（S 端子）", attach, {.id = ImageEffectId::NTSC_SVIDEO}},
		{"NTSC（复合视频）", attach, {.id = ImageEffectId::NTSC_COMPOSITE}},
		{"NTSC（射频 RF）", attach, {.id = ImageEffectId::NTSC_RF}},
		{"辉光（Bloom）", attach, {.id = ImageEffectId::BLOOM}},
		{"卡通（描边）", attach, {.id = ImageEffectId::CARTOON}},
		{"自然色彩（NTSC 校正）", attach, {.id = ImageEffectId::NATURAL_VISION}},
		{"Trinitron 色彩（RGB）", attach, {.id = ImageEffectId::LUT_TRINITRON_RGB}},
		{"Trinitron 色彩（复合视频）", attach, {.id = ImageEffectId::LUT_TRINITRON_COMPOSITE}},
		{"色彩校准（YIQ）", attach, {.id = ImageEffectId::CALIBRATOR}},
		{"增亮", attach, {.id = ImageEffectId::BRIGHTNESS}},
		{"Gamma 提亮暗部", attach, {.id = ImageEffectId::GAMMA}},
		{"锐化", attach, {.id = ImageEffectId::SHARPEN}},
		{"去色带（Deband）", attach, {.id = ImageEffectId::DEBAND}},
		{"胶片颗粒", attach, {.id = ImageEffectId::FILM_GRAIN}},
		{"色盲辅助（红色弱）", attach, {.id = ImageEffectId::DALTONIZE_PROTANOPIA}},
		{"色盲辅助（绿色弱）", attach, {.id = ImageEffectId::DALTONIZE_DEUTERANOPIA}},
		{"色盲辅助（蓝色弱）", attach, {.id = ImageEffectId::DALTONIZE_TRITANOPIA}},
		{"水平翻转", attach, {.id = ImageEffectId::FLIP_HORIZONTAL}},
	},
	imgEffect
	{
		"图像效果", attach,
		MenuId{videoLayer_.effectId()},
		imgEffectItem,
		{
			.defaultItemOnSelect = [this](TextMenuItem &item)
			{
				videoLayer.setEffect(system(), ImageEffectId(item.id.val), app().videoEffectPixelFormat());
				updateCrtTuningItems();
				postDraw();
				app().viewController().postDrawToEmuWindows();
			}
		},
	},
	overlayEffectItem
	{
		{"关",            attach, {.id = 0}},
		{"扫描线",      attach, {.id = ImageOverlayId::SCANLINES}},
		{"扫描线 2倍",   attach, {.id = ImageOverlayId::SCANLINES_2}},
		{"LCD 网格",       attach, {.id = ImageOverlayId::LCD}},
		{"像素网格",     attach, {.id = ImageOverlayId::PIXEL_GRID}},
		{"CRT 遮罩",       attach, {.id = ImageOverlayId::CRT_MASK}},
		{"CRT 遮罩 0.5倍",   attach, {.id = ImageOverlayId::CRT_MASK_2}},
		{"CRT 栅格",     attach, {.id = ImageOverlayId::CRT_GRILLE}},
		{"CRT 栅格 0.5倍", attach, {.id = ImageOverlayId::CRT_GRILLE_2}}
	},
	overlayEffect
	{
		"叠加效果", attach,
		MenuId{videoLayer_.overlayEffectId()},
		overlayEffectItem,
		{
			.defaultItemOnSelect = [this](TextMenuItem &item)
			{
				videoLayer.setOverlay(ImageOverlayId(item.id.val));
				app().viewController().postDrawToEmuWindows();
			}
		},
	},
	overlayEffectLevelItem
	{
		{"100%", attach, {.id = 100}},
		{"75%",  attach, {.id = 75}},
		{"50%",  attach, {.id = 50}},
		{"25%",  attach, {.id = 25}},
		{"自定义", attach,
			[this](const Input::Event &e)
			{
				pushAndShowNewCollectValueRangeInputView<int, 0, 100>(attachParams(), e, "输入 0 到 100", "",
					[this](CollectTextInputView &, auto val)
					{
						videoLayer.setOverlayIntensity(val / 100.f);
						app().viewController().postDrawToEmuWindows();
						overlayEffectLevel.setSelected(MenuId{val}, *this);
						dismissPrevious();
						return true;
					});
				return false;
			}, {.id = defaultMenuId}
		},
	},
	overlayEffectLevel
	{
		"叠加效果强度", attach,
		MenuId{videoLayer_.overlayIntensity() * 100.f},
		overlayEffectLevelItem,
		{
			.onSetDisplayString = [this](auto, Gfx::Text& t)
			{
				t.resetString(std::format("{}%", int(videoLayer.overlayIntensity() * 100.f)));
				return true;
			},
			.defaultItemOnSelect = [this](TextMenuItem &item)
			{
				videoLayer.setOverlayIntensity(item.id / 100.f);
				app().viewController().postDrawToEmuWindows();
			}
		},
	},
	crtGlowItem
	{
		{"0%（关闭）", attach, {.id = 0}},
		{"50%", attach, {.id = 50}},
		{"100%（默认）", attach, {.id = 100}},
		{"150%", attach, {.id = 150}},
		{"200%", attach, {.id = 200}},
		{"自定义", attach,
			[this](const Input::Event &e)
			{
				pushAndShowNewCollectValueRangeInputView<int, 0, 200>(attachParams(), e, "输入 0 到 200", "",
					[this](CollectTextInputView &, auto val)
					{
						videoLayer.setCrtTuning(int(val), videoLayer.crtPattern(), videoLayer.crtCurvature());
						app().viewController().postDrawToEmuWindows();
						crtGlow.setSelected(MenuId{val}, *this);
						dismissPrevious();
						return true;
					});
				return false;
			}, {.id = defaultMenuId}
		},
	},
	crtGlow
	{
		"CRT 电视：辉光强度", attach,
		MenuId{videoLayer_.crtGlow()},
		crtGlowItem,
		{
			.onSetDisplayString = [this](auto, Gfx::Text& t)
			{
				t.resetString(std::format("{}%", videoLayer.crtGlow()));
				return true;
			},
			.defaultItemOnSelect = [this](TextMenuItem &item)
			{
				videoLayer.setCrtTuning(int(item.id), videoLayer.crtPattern(), videoLayer.crtCurvature());
				app().viewController().postDrawToEmuWindows();
			}
		},
	},
	crtPatternItem
	{
		{"0%（关闭）", attach, {.id = 0}},
		{"25%", attach, {.id = 25}},
		{"50%", attach, {.id = 50}},
		{"75%", attach, {.id = 75}},
		{"100%（默认）", attach, {.id = 100}},
		{"自定义", attach,
			[this](const Input::Event &e)
			{
				pushAndShowNewCollectValueRangeInputView<int, 0, 100>(attachParams(), e, "输入 0 到 100", "",
					[this](CollectTextInputView &, auto val)
					{
						videoLayer.setCrtTuning(videoLayer.crtGlow(), int(val), videoLayer.crtCurvature());
						app().viewController().postDrawToEmuWindows();
						crtPattern.setSelected(MenuId{val}, *this);
						dismissPrevious();
						return true;
					});
				return false;
			}, {.id = defaultMenuId}
		},
	},
	crtPattern
	{
		"CRT 电视：扫描线 / 点阵强度", attach,
		MenuId{videoLayer_.crtPattern()},
		crtPatternItem,
		{
			.onSetDisplayString = [this](auto, Gfx::Text& t)
			{
				t.resetString(std::format("{}%", videoLayer.crtPattern()));
				return true;
			},
			.defaultItemOnSelect = [this](TextMenuItem &item)
			{
				videoLayer.setCrtTuning(videoLayer.crtGlow(), int(item.id), videoLayer.crtCurvature());
				app().viewController().postDrawToEmuWindows();
			}
		},
	},
	crtCurvatureItem
	{
		{"0%（平面）", attach, {.id = 0}},
		{"50%", attach, {.id = 50}},
		{"100%（默认）", attach, {.id = 100}},
		{"150%", attach, {.id = 150}},
		{"200%", attach, {.id = 200}},
		{"自定义", attach,
			[this](const Input::Event &e)
			{
				pushAndShowNewCollectValueRangeInputView<int, 0, 200>(attachParams(), e, "输入 0 到 200", "",
					[this](CollectTextInputView &, auto val)
					{
						videoLayer.setCrtTuning(videoLayer.crtGlow(), videoLayer.crtPattern(), int(val));
						app().viewController().postDrawToEmuWindows();
						crtCurvature.setSelected(MenuId{val}, *this);
						dismissPrevious();
						return true;
					});
				return false;
			}, {.id = defaultMenuId}
		},
	},
	crtCurvature
	{
		"CRT 电视：屏幕曲面程度", attach,
		MenuId{videoLayer_.crtCurvature()},
		crtCurvatureItem,
		{
			.onSetDisplayString = [this](auto, Gfx::Text& t)
			{
				t.resetString(std::format("{}%", videoLayer.crtCurvature()));
				return true;
			},
			.defaultItemOnSelect = [this](TextMenuItem &item)
			{
				videoLayer.setCrtTuning(videoLayer.crtGlow(), videoLayer.crtPattern(), int(item.id));
				app().viewController().postDrawToEmuWindows();
			}
		},
	},
	imgEffectPixelFormatItem
	{
		{"自动（匹配显示格式）", attach, {.id = PixelFormatId::Unset}},
		{"RGBA8888",                    attach, {.id = PixelFormatId::RGBA8888}},
		{"RGB565",                      attach, {.id = PixelFormatId::RGB565}},
	},
	imgEffectPixelFormat
	{
		"效果颜色格式", attach,
		MenuId{app().imageEffectPixelFormat.value()},
		imgEffectPixelFormatItem,
		{
			.onSetDisplayString = [this](auto idx, Gfx::Text &t)
			{
				if(idx == 0)
				{
					t.resetString(app().videoEffectPixelFormat().name());
					return true;
				}
				else
					return false;
			},
			.defaultItemOnSelect = [this](TextMenuItem &item)
			{
				app().imageEffectPixelFormat = PixelFormatId(item.id.val);
				videoLayer.setEffectFormat(app().videoEffectPixelFormat());
				app().viewController().postDrawToEmuWindows();
			}
		},
	},
	windowPixelFormatItem
	{
		[&]
		{
			decltype(windowPixelFormatItem) items;
			auto setWindowDrawableConfigDel = [this](TextMenuItem &item)
			{
				auto conf = unpackDrawableConfig(item.id);
				if(!app().setWindowDrawableConfig(conf))
				{
					app().postMessage("重启应用使选项生效");
					return;
				}
				renderPixelFormat.updateDisplayString();
				imgEffectPixelFormat.updateDisplayString();
			};
			items.emplace_back("自动", attach, setWindowDrawableConfigDel, MenuItem::Config{.id = 0});
			for(auto desc: renderer().supportedDrawableConfigs())
			{
				items.emplace_back(desc.name, attach, setWindowDrawableConfigDel, MenuItem::Config{.id = pack(desc.config)});
			}
			return items;
		}()
	},
	windowPixelFormat
	{
		"显示颜色格式", attach,
		MenuId{pack(app().windowDrawableConfig)},
		windowPixelFormatItem,
		{
			.onSetDisplayString = [this](auto idx, Gfx::Text &t)
			{
				if(idx == 0)
				{
					t.resetString(autoWindowPixelFormatStr(appContext()));
					return true;
				}
				else
					return false;
			}
		},
	},
	secondDisplay
	{
		"第二窗口（仅测试用）", attach,
		false,
		[this](BoolMenuItem &item)
		{
			app().setEmuViewOnExtraWindow(item.flipBoolValue(*this), appContext().mainScreen());
		}
	},
	showOnSecondScreen
	{
		"外接屏幕", attach,
		app().showOnSecondScreen,
		"系统默认", "游戏画面",
		[this](BoolMenuItem &item)
		{
			app().showOnSecondScreen = item.flipBoolValue(*this);
			if(appContext().screens().size() > 1)
				app().setEmuViewOnExtraWindow(app().showOnSecondScreen, *appContext().screens()[1]);
		}
	},
	renderPixelFormatItem
	{
		{"自动（匹配显示格式）", attach, {.id = PixelFormatId::Unset}},
		{"RGBA8888",                    attach, {.id = PixelFormatId::RGBA8888}},
		{"RGB565",                      attach, {.id = PixelFormatId::RGB565}},
	},
	renderPixelFormat
	{
		"渲染颜色格式", attach,
		MenuId{app().renderPixelFormat.value().id},
		renderPixelFormatItem,
		{
			.onSetDisplayString = [this](auto idx, Gfx::Text &t)
			{
				if(idx == 0)
				{
					t.resetString(emuVideo().internalRenderPixelFormat().name());
					return true;
				}
				return false;
			},
			.defaultItemOnSelect = [this](TextMenuItem &item) { app().setRenderPixelFormat(PixelFormatId(item.id.val)); }
		},
	},
	brightnessItem
	{
		{
			"默认", attach, [this](View &v)
			{
				videoLayer.setBrightness(1.f, ImageChannel::All);
				setAllColorLevelsSelected(MenuId{100});
				v.dismiss();
			}
		},
		{"自定义", attach, setVideoBrightnessCustomDel(ImageChannel::All)},
	},
	redItem
	{
		{"默认", attach, [this](){ videoLayer.setBrightness(1.f, ImageChannel::Red); }, {.id = 100}},
		{"自定义", attach, setVideoBrightnessCustomDel(ImageChannel::Red), {.id = defaultMenuId}},
	},
	greenItem
	{
		{"默认", attach, [this](){ videoLayer.setBrightness(1.f, ImageChannel::Green); }, {.id = 100}},
		{"自定义", attach, setVideoBrightnessCustomDel(ImageChannel::Green), {.id = defaultMenuId}},
	},
	blueItem
	{
		{"默认", attach, [this](){ videoLayer.setBrightness(1.f, ImageChannel::Blue); }, {.id = 100}},
		{"自定义", attach, setVideoBrightnessCustomDel(ImageChannel::Blue), {.id = defaultMenuId}},
	},
	brightness
	{
		"设置所有等级", attach,
		[this](const Input::Event &e)
		{
			pushAndShow(makeViewWithName<TableView>("所有等级", brightnessItem), e);
		}
	},
	red
	{
		"红色", attach,
		MenuId{videoLayer_.channelBrightnessAsInt(ImageChannel::Red)},
		redItem,
		{
			.onSetDisplayString = [this](auto, Gfx::Text& t)
			{
				t.resetString(std::format("{}%", videoLayer.channelBrightnessAsInt(ImageChannel::Red)));
				return true;
			}
		},
	},
	green
	{
		"绿色", attach,
		MenuId{videoLayer_.channelBrightnessAsInt(ImageChannel::Green)},
		greenItem,
		{
			.onSetDisplayString = [this](auto, Gfx::Text& t)
			{
				t.resetString(std::format("{}%", videoLayer.channelBrightnessAsInt(ImageChannel::Green)));
				return true;
			}
		},
	},
	blue
	{
		"蓝色", attach,
		MenuId{videoLayer_.channelBrightnessAsInt(ImageChannel::Blue)},
		blueItem,
		{
			.onSetDisplayString = [this](auto, Gfx::Text& t)
			{
				t.resetString(std::format("{}%", videoLayer.channelBrightnessAsInt(ImageChannel::Blue)));
				return true;
			}
		},
	},
	colorLevelsHeading{"颜色等级", attach},
	advancedHeading{"高级", attach},
	systemSpecificHeading{"系统专用", attach}
{
	if(!customMenu)
	{
		loadStockItems();
	}
}

// Only the CRT TV effects read these; greyed out for any other effect
void VideoOptionView::updateCrtTuningItems()
{
	auto id = videoLayer.effectId();
	crtGlow.setActive(isCrtTvEffect(id));
	crtPattern.setActive(isCrtTvEffect(id));
	crtCurvature.setActive(isCurvedCrtTvEffect(id));
}

void VideoOptionView::place()
{
	aspectRatio.setSelected(std::bit_cast<MenuId>(app().videoAspectRatio()), *this);
	TableView::place();
}

void VideoOptionView::loadStockItems()
{
	item.emplace_back(&imgFilter);
	item.emplace_back(&imgEffect);
	updateCrtTuningItems();
	item.emplace_back(&crtGlow);
	item.emplace_back(&crtPattern);
	item.emplace_back(&crtCurvature);
	item.emplace_back(&overlayEffect);
	item.emplace_back(&overlayEffectLevel);
	item.emplace_back(&contentScale);
	item.emplace_back(&menuScale);
	item.emplace_back(&aspectRatio);
	item.emplace_back(&contentRotation);
	placeVideo.setActive(system().hasContent());
	item.emplace_back(&placeVideo);
	item.emplace_back(&colorLevelsHeading);
	item.emplace_back(&brightness);
	item.emplace_back(&red);
	item.emplace_back(&green);
	item.emplace_back(&blue);
	item.emplace_back(&advancedHeading);
	item.emplace_back(&textureBufferMode);
	if(windowPixelFormatItem.size() > 2)
	{
		item.emplace_back(&windowPixelFormat);
	}
	if(EmuSystem::canRenderMultipleFormats())
		item.emplace_back(&renderPixelFormat);
	item.emplace_back(&imgEffectPixelFormat);
	if(used(secondDisplay))
		item.emplace_back(&secondDisplay);
	if(used(showOnSecondScreen) && app().supportsShowOnSecondScreen(appContext()))
		item.emplace_back(&showOnSecondScreen);
}

TextMenuItem::SelectDelegate VideoOptionView::setVideoBrightnessCustomDel(ImageChannel ch)
{
	return [=, this](const Input::Event &e)
	{
		pushAndShowNewCollectValueRangeInputView<int, 0, 200>(attachParams(), e, "输入 0 到 200", "",
			[=, this](CollectTextInputView &, auto val)
			{
				videoLayer.setBrightness(val / 100.f, ch);
				if(ch == ImageChannel::All)
					setAllColorLevelsSelected(MenuId{val});
				else
					[&]() -> MultiChoiceMenuItem&
					{
						switch(ch)
						{
							case ImageChannel::All: break;
							case ImageChannel::Red: return red;
							case ImageChannel::Green: return green;
							case ImageChannel::Blue: return blue;
						}
						unreachable();
					}().setSelected(MenuId{val}, *this);
				dismissPrevious();
				return true;
			});
		return false;
	};
}

void VideoOptionView::setAllColorLevelsSelected(MenuId val)
{
	red.setSelected(val, *this);
	green.setSelected(val, *this);
	blue.setSelected(val, *this);
}

EmuVideo &VideoOptionView::emuVideo() const
{
	return videoLayer.video;
}

}
