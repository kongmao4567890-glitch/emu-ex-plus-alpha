/*  This file is part of Imagine.

	Imagine is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Imagine is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Imagine.  If not, see <http://www.gnu.org/licenses/> */

#include <imagine/gfx/GfxText.hh>
#include <imagine/gfx/RendererCommands.hh>
#include <imagine/gfx/Mat4.hh>
#include <imagine/gfx/BasicEffect.hh>
#include <imagine/gfx/GlyphTextureSet.hh>
#include <imagine/util/ctype.hh>
#include <imagine/logger/SystemLogger.hh>

namespace IG::Gfx
{

static SystemLogger log{"GfxText"};

// CJK/fullwidth code points are laid out one character per text block so lines
// can wrap between any two of them, since they aren't separated by spaces.
static constexpr bool isWideChar(char16_t c)
{
	return (c >= 0x1100 && c <= 0x115F)  // Hangul Jamo
		|| (c >= 0x2E80 && c <= 0x303E)  // CJK radicals, Kangxi radicals, CJK symbols & punctuation
		|| (c >= 0x3041 && c <= 0x33FF)  // Kana, Hangul compatibility Jamo, CJK compatibility
		|| (c >= 0x3400 && c <= 0x4DBF)  // CJK unified ideographs extension A
		|| (c >= 0x4E00 && c <= 0x9FFF)  // CJK unified ideographs
		|| (c >= 0xA000 && c <= 0xA4CF)  // Yi
		|| (c >= 0xAC00 && c <= 0xD7A3)  // Hangul syllables
		|| (c >= 0xF900 && c <= 0xFAFF)  // CJK compatibility ideographs
		|| (c >= 0xFE30 && c <= 0xFE4F)  // CJK compatibility forms
		|| (c >= 0xFF01 && c <= 0xFF60)  // Fullwidth forms
		|| (c >= 0xFFE0 && c <= 0xFFE6);
}

// Characters that may not start a line, so no break is allowed before them
static constexpr bool noBreakBefore(char16_t c)
{
	switch(c)
	{
		case u'\u3001': case u'\u3002': case u'\uFF0C': case u'\uFF0E': case u'\uFF1A': case u'\uFF1B':
		case u'\uFF01': case u'\uFF1F': case u'\uFF09': case u'\uFF3D': case u'\uFF5D': case u'\u3015':
		case u'\u3009': case u'\u300B': case u'\u300D': case u'\u300F': case u'\u3011': case u'\u2019':
		case u'\u201D': case u'\u2026': case u'\u2014': case u'\u30FB': case u'\u30FC': case u'\u3005':
		case u'\uFF05': case u'\uFF1E':
			return true;
	}
	return false;
}

// Characters that may not end a line, so no break is allowed after them
static constexpr bool noBreakAfter(char16_t c)
{
	switch(c)
	{
		case u'\uFF08': case u'\uFF3B': case u'\uFF5B': case u'\u3014': case u'\u3008': case u'\u300A':
		case u'\u300C': case u'\u300E': case u'\u3010': case u'\u2018': case u'\u201C': case u'\uFF04':
		case u'\uFF03':
			return true;
	}
	return false;
}

// True if a new breakable text block starts at `c` (following `prevC`)
static constexpr bool startsTextBlock(char16_t c, char16_t prevC)
{
	if(noBreakBefore(c) || noBreakAfter(prevC))
		return false;
	if(isGraph(c) && isSpace(prevC))
		return true;
	if(!prevC)
		return false;
	// break between two wide chars, and where a wide char meets Latin text
	return isWideChar(c) || (isGraph(c) && isWideChar(prevC));
}

// Advance used for characters with no glyph (spaces and other blanks), so
// measuring a string and writing its vertices always agree
static int blankAdvance(int c, int spaceX)
{
	if(c == 0x3000) // ideographic space is full-width
		return spaceX * 2;
	return spaceX;
}

static int xSizeOfChar(Renderer &r, GlyphTextureSet *face_, int c, int spaceX)
{
	assume(c != '\0');
	if(c == ' ')
		return spaceX;
	if(c == '\n')
		return 0;
	auto gly = face_->glyphEntry(r, c);
	if(gly)
		return gly->metrics.xAdvance;
	else
		return blankAdvance(c, spaceX);
}

void Text::makeGlyphs()
{
	if(!hasText()) [[unlikely]]
		return;
	for(auto c : textStr)
	{
		face_->glyphEntry(renderer(), c);
	}
}

auto writeSpan(Renderer &r, auto quadsIt, WPt pos, std::u16string_view strView, GlyphTextureSet *face_, int spaceSize)
{
	for(auto c : strView)
	{
		if(c == '\n')
		{
			continue;
		}
		auto gly = face_->glyphEntry(r, c, false);
		if(!gly)
		{
			//log.info("no glyph for:{:X}", c);
			pos.x += blankAdvance(c, spaceSize);
			continue;
		}
		auto &[glyph, metrics] = *gly;
		auto drawPos = pos.as<int16_t>() + metrics.offset.negateY();
		pos.x += metrics.xAdvance;
		ITexQuad quad
		{
			{.bounds = {drawPos, (drawPos + metrics.size)}, .textureBounds = ITexQuad::unitTexCoordRect()}
		};
		quadsIt = std::ranges::copy(quad.v, quadsIt).out;
	}
	return quadsIt;
}

bool Text::compile(TextLayoutConfig conf)
{
	if(!hasText()) [[unlikely]]
	{
		if(!face_)
			log.warn("called compile() before setting face");
		return false;
	}
	assume(quads.hasTask());
	auto &r = renderer();
	if(sizeBeforeLineSpans)
	{
		textStr.resize(stringSize());
		sizeBeforeLineSpans = {};
	}
	metrics = face_->metrics();
	auto [nominalHeight, spaceSize, yLineStart] = metrics;
	int lines = 1;
	std::vector<LineSpan> lineInfo;
	int xLineSize = 0, maxXLineSize = 0;
	char16_t prevC = 0;
	int textBlockSize = 0;
	int textBlockIdx = 0, currLineIdx = 0;
	int charIdx = 0, charsInLine = 0;
	for(auto c : textStr)
	{
		auto cSize = xSizeOfChar(r, face_, c, spaceSize);
		charsInLine++;

		// Is this the start of a text block?
		if(startsTextBlock(c, prevC))
		{
			textBlockIdx = charIdx;
			textBlockSize = 0;
		}
		xLineSize += cSize;
		textBlockSize += cSize;
		bool lineHasMultipleBlocks = textBlockIdx != currLineIdx;
		bool lineExceedsMaxSize = xLineSize > conf.maxLineSize;
		if(lines < conf.maxLines)
		{
			bool wentToNextLine = false;
			// Go to next line?
			if(c == '\n' || (lineExceedsMaxSize && !lineHasMultipleBlocks))
			{
				wentToNextLine = true;
				// Don't break text
				//log.info("new line {} without text break @ char {}, {} chars in line", lines+1, charIdx, charsInLine);
				lineInfo.emplace_back(xLineSize, charsInLine);
				maxXLineSize = std::max(xLineSize, maxXLineSize);
				xLineSize = 0;
				charsInLine = 0;
			}
			else if(lineExceedsMaxSize && lineHasMultipleBlocks)
			{
				wentToNextLine = true;
				// Line has more than 1 block and is too big, needs text break
				//log.info("new line {} with text break @ char {}, {} chars in line", lines+1, charIdx, charsInLine);
				xLineSize -= textBlockSize;
				int charsInNextLine = (charIdx - textBlockIdx) + 1;
				lineInfo.emplace_back(xLineSize, charsInLine - charsInNextLine);
				maxXLineSize = std::max(xLineSize, maxXLineSize);
				xLineSize = textBlockSize;
				charsInLine = charsInNextLine;
				//log.info("break @ char {} with line starting @ {}, {} chars moved to next line, leaving {}", textBlockIdx, currLineIdx, charsInNextLine, lineInfo[lines-1].chars);
			}
			if(wentToNextLine)
			{
				textBlockIdx = currLineIdx = charIdx+1;
				textBlockSize = 0;
				lines++;
			}
		}
		charIdx++;
		prevC = c;
	}
	if(lines > 1) // Encode LineSpan metadata (1 line case doesn't use per-line info)
	{
		sizeBeforeLineSpans = textStr.size();
		for(auto &span : lineInfo)
		{
			LineSpan{span.xSize, span.chars}.encodeTo(textStr);
		}
		LineSpan{xLineSize, (uint16_t)charsInLine}.encodeTo(textStr);
	}
	maxXLineSize = std::max(xLineSize, maxXLineSize);
	xSize = maxXLineSize;
	ySize = nominalHeight * lines;

	// write vertex data
	WPt pos{0, nominalHeight - yLineStart};
	quads.reset({.size = size_t(charIdx)});
	auto mappedVerts = quads.map();
	if(lines > 1)
	{
		auto s = textStr.data();
		auto spansPtr = &textStr[sizeBeforeLineSpans];
		auto vertsIt = mappedVerts.begin();
		auto startingXPos = [&](auto xLineSize)
		{
			switch(conf.alignment)
			{
				case TextAlignment::left: return 0;
				case TextAlignment::center: return (xSize - xLineSize) / 2;
				case TextAlignment::right: return xSize - xLineSize;
			}
			std::unreachable();
		};
		for([[maybe_unused]] auto i: iotaCount(lines))
		{
			auto [xLineSize, charsToDraw] = LineSpan::decode({spansPtr, LineSpan::encodedChar16Size});
			spansPtr += LineSpan::encodedChar16Size;
			pos.x = startingXPos(xLineSize);
			//log.info("line:{} chars:{} ", i, charsToDraw);
			vertsIt = writeSpan(r, vertsIt, pos, std::u16string_view{s, charsToDraw}, face_, spaceSize);
			s += charsToDraw;
			pos.y += nominalHeight;
		}
	}
	else
	{
		writeSpan(r, mappedVerts.begin(), pos, std::u16string_view{textStr}, face_, spaceSize);
	}
	return true;
}

static int drawSpan(RendererCommands &cmds, std::u16string_view strView, int spriteOffset, GlyphTextureSet *face_)
{
	auto &renderer = cmds.renderer();
	auto &basicEffect = cmds.basicEffect();
	for(auto c : strView)
	{
		if(c == '\n')
		{
			continue;
		}
		auto gly = face_->glyphEntry(renderer, c, false);
		if(!gly)
		{
			//log.info("no glyph for {:X}", c);
			continue;
		}
		auto &[glyph, metrics] = *gly;
		basicEffect.drawSprite(cmds, spriteOffset++, glyph);
	}
	return spriteOffset;
}

void Text::draw(RendererCommands &cmds, WPt pos, _2DOrigin o, Color c) const
{
	cmds.setColor(c);
	draw(cmds, pos, o);
}

void Text::draw(RendererCommands &cmds, WPt pos, _2DOrigin o) const
{
	if(!hasText()) [[unlikely]]
		return;
	cmds.set(BlendMode::ALPHA);
	pos.x = o.adjustX(pos.x, xSize, LT2DO);
	if(o.onBottom())
		pos.y -= ySize;
	else if(o.onYCenter())
		pos.y -= ySize / 2;
	//log.info("drawing text @ {},{}, size:{},{}", xPos, yPos, xSize, ySize);
	cmds.basicEffect().setModelView(cmds, Mat4::makeTranslate({pos.x, pos.y, 0}));
	cmds.setVertexArray(quads);
	auto lines = currentLines();
	if(lines > 1)
	{
		auto s = textStr.data();
		auto spansPtr = &textStr[sizeBeforeLineSpans];
		int spriteOffset = 0;
		for([[maybe_unused]] auto i: iotaCount(lines))
		{
			auto [xLineSize, charsToDraw] = LineSpan::decode({spansPtr, LineSpan::encodedChar16Size});
			spansPtr += LineSpan::encodedChar16Size;
			//log.info("line:{} chars:{}", i, charsToDraw);
			spriteOffset = drawSpan(cmds, std::u16string_view{s, charsToDraw}, spriteOffset, face_);
			s += charsToDraw;
		}
	}
	else
	{
		drawSpan(cmds, std::u16string_view{textStr}, 0, face_);
	}
}

uint16_t Text::currentLines() const
{
	if(sizeBeforeLineSpans)
	{
		// count of LineSpans stored at the end of textStr
		return (textStr.size() - sizeBeforeLineSpans) / LineSpan::encodedChar16Size;
	}
	else
	{
		return 1;
	}
}

size_t Text::stringSize() const
{
	if(sizeBeforeLineSpans)
	{
		assume(sizeBeforeLineSpans < textStr.size());
		return sizeBeforeLineSpans;
	}
	else
	{
		return textStr.size();
	}
}

bool Text::isVisible() const
{
	return stringSize();
}

std::u16string_view Text::stringView() const
{
	return {textStr.data(), stringSize()};
}

std::u16string Text::string() const
{
	return std::u16string{stringView()};
}

Renderer &Text::renderer() { return quads.renderer(); }

bool Text::hasText() const
{
	return face_ && stringSize();
}

void Text::LineSpan::encodeTo(std::u16string &outStr)
{
	auto newSize = outStr.size() + 3;
	outStr.resize_and_overwrite(newSize, [&](char16_t *buf, size_t)
	{
		buf[newSize - 3] = chars;
		buf[newSize - 2] = char16_t(xSize & 0xFFFF);
		buf[newSize - 1] = char16_t(xSize >> 16);
		return newSize;
	});
}

Text::LineSpan Text::LineSpan::decode(std::u16string_view str)
{
	assume(str.size() >= 3);
	auto xSize = str[1] | (str[2] << 16);
	return {xSize, str[0]};
}

}
