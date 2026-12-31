#include "rclient.h"

#include <base/io.h>
#include <base/log.h>
#include <base/str.h>

#include <engine/shared/config.h>
#include <engine/shared/json.h>
#include <engine/shared/jsonwriter.h>
#include <engine/storage.h>

#include <game/editor/auto_map.h>
#include <game/editor/enums.h>
#include <game/editor/mapitems/layer_tiles.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>

// Editor references start at 1. Presets skip "Game Layer" and append hookthrough and four teleporters.
static constexpr int RED_TELE_SLOT = std::size(AUTOMAP_REFERENCE_NAMES);
static constexpr int BLUE_TELE_SLOT = RED_TELE_SLOT + 1;
static_assert(RED_TELE_SLOT + 4 == CRClient::NUM_ENTITY_STYLES);

const std::array<CRClient::CEntityStyle, CRClient::NUM_ENTITY_STYLES> CRClient::ms_aEntityStyles = {{
#define ENTITY_STYLE(Tile, Name) {Tile, g_Config.m_##Name, g_Config.m_##Name##Rule, g_Config.m_##Name##Color}
	ENTITY_STYLE(TILE_SOLID, RcEntitiesHookable),
	ENTITY_STYLE(TILE_DEATH, RcEntitiesDeath),
	ENTITY_STYLE(TILE_NOHOOK, RcEntitiesUnhookable),
	ENTITY_STYLE(TILE_FREEZE, RcEntitiesFreeze),
	ENTITY_STYLE(TILE_UNFREEZE, RcEntitiesUnfreeze),
	ENTITY_STYLE(TILE_DFREEZE, RcEntitiesDeepFreeze),
	ENTITY_STYLE(TILE_DUNFREEZE, RcEntitiesDeepUnfreeze),
	ENTITY_STYLE(TILE_LFREEZE, RcEntitiesLiveFreeze),
	ENTITY_STYLE(TILE_LUNFREEZE, RcEntitiesLiveUnfreeze),
	ENTITY_STYLE(TILE_THROUGH_CUT, RcEntitiesHookthrough),
	ENTITY_STYLE(TILE_TELEINEVIL, RcEntitiesTeleIn),
	ENTITY_STYLE(TILE_TELEIN, RcEntitiesTeleInBlue),
	ENTITY_STYLE(TILE_TELEOUT, RcEntitiesTeleOut),
	ENTITY_STYLE(TILE_TELECHECK, RcEntitiesTeleCheck),
#undef ENTITY_STYLE
}};

CRClient::CEntityPreset CRClient::CEntityPreset::Capture(const char *pName)
{
	CEntityPreset Preset{pName, false, g_Config.m_ClBackgroundEntitiesColor, g_Config.m_ClOverlayEntities, {}};
	for(size_t Slot = 0; Slot < ms_aEntityStyles.size(); ++Slot)
	{
		const auto &Style = ms_aEntityStyles[Slot];
		Preset.m_aTiles[Slot] = {Style.m_aImage, Style.m_AutoRule, Style.m_Color};
	}
	return Preset;
}

bool CRClient::CEntityPreset::Matches() const
{
	if(m_Background != g_Config.m_ClBackgroundEntitiesColor || m_Overlay != g_Config.m_ClOverlayEntities)
		return false;
	return std::equal(m_aTiles.begin(), m_aTiles.end(), ms_aEntityStyles.begin(), [](const CTileStyle &Tile, const CEntityStyle &Style) {
		return Tile.m_Image == Style.m_aImage && Tile.m_Rule == Style.m_AutoRule && Tile.m_Color == Style.m_Color;
	});
}

void CRClient::CEntityPreset::Apply() const
{
	g_Config.m_ClBackgroundEntitiesColor = m_Background;
	g_Config.m_ClOverlayEntities = m_Overlay;
	for(size_t Slot = 0; Slot < ms_aEntityStyles.size(); ++Slot)
	{
		const auto &Style = ms_aEntityStyles[Slot];
		const auto &Tile = m_aTiles[Slot];
		str_copy(Style.m_aImage, Tile.m_Image.c_str());
		Style.m_AutoRule = Tile.m_Rule;
		Style.m_Color = Tile.m_Color;
	}
}

static constexpr const char *ENTITY_PRESETS_FILE = "rc_entity_presets.json";

static std::optional<std::string> ReadEntityPresets(IStorage *pStorage)
{
	if(!pStorage->FileExists(ENTITY_PRESETS_FILE, IStorage::TYPE_SAVE))
		return "[]";
	std::unique_ptr<char, decltype(&std::free)> pData(pStorage->ReadFileStr(ENTITY_PRESETS_FILE, IStorage::TYPE_SAVE), std::free);
	if(!pData)
		return std::nullopt;
	return pData.get();
}

void CRClient::CEntityPresets::Load(IStorage *pStorage)
{
	using CTileStyle = CEntityPreset::CTileStyle;
	auto Color = [](unsigned Argb) { return color_cast<ColorHSLA>(ColorRGBA(Argb, true)).Pack(); };
	auto Panels = [&](int Rule, unsigned Argb) -> CTileStyle { return {"rc_panels", Rule, Color(Argb)}; };
	auto Builtin = [&](const char *pName, unsigned Background, unsigned Hook, CTileStyle NoHook, CTileStyle Freeze, unsigned Hookthrough) {
		CEntityPreset Preset{pName, true, color_cast<ColorHSLA>(ColorRGBA(Background)).Pack(false), 100, {}};
		Preset.m_aTiles = {{
			Panels(0, Hook),
			Panels(11, 0xFFFF8079), // Death
			std::move(NoHook),
			std::move(Freeze),
			Panels(6, 0xFFC6F9FF), // Unfreeze
			Panels(7, 0xFFCEADFF), // Deep freeze
			Panels(8, 0xFFE5D3FF), // Deep unfreeze
			Panels(9, 0xFFFFB373), // Live freeze
			Panels(10, 0xFFFFE7B5), // Live unfreeze
			Panels(0, Hookthrough),
			Panels(0, 0xFFFF7060), // Red entrance
			Panels(0, 0xFF659FFF), // Blue entrance
			Panels(0, 0xFF85FFA5), // Exit
			Panels(0, 0xFFEAB0FE), // Checkpoint
		}};
		return Preset;
	};
	m_vPresets = {
		Builtin("Slate", 0x344860, 0xFFF4F8FF, Panels(0, 0xFF939BA7), {"ddmax_freeze", 1, Color(0xDC101E30)}, 0x9278D4FA),
		Builtin("Lagoon", 0x172D49, 0xFFB4DEFA, Panels(12, 0xFF6698C3), {"ddmax_freeze", 1, Color(0xBF205790)}, 0x9262F2D0),
		Builtin("Autumn", 0x46313E, 0xFFFFDB99, Panels(0, 0xFFC38980), {"basic_freeze", 3, Color(0xE0221422)}, 0x92FF9970),
	};

	m_Source = ReadEntityPresets(pStorage);
	if(!m_Source)
		return;
	std::unique_ptr<json_value, decltype(&json_value_free)> pRoot(JsonParse(m_Source->data(), m_Source->size()), json_value_free);
	if(!pRoot || pRoot->type != json_array)
	{
		m_Source.reset();
		return;
	}

	auto ValidColor = [](const json_value &Value) {
		// Older writers stored packed colors as signed 32-bit integers.
		return Value.type == json_integer && Value.u.integer >= std::numeric_limits<int>::min() && Value.u.integer <= std::numeric_limits<unsigned>::max();
	};
	for(int EntryIndex = 0; EntryIndex < json_array_length(pRoot.get()); ++EntryIndex)
	{
		const auto &Entry = (*pRoot)[EntryIndex];
		const char *pName = Entry["name"];
		const auto &Tiles = Entry["tiles"];
		const int NumTiles = Tiles.type == json_array ? json_array_length(&Tiles) : 0;
		const bool KnownLayout = NumTiles == 9 || NumTiles == 10 || NumTiles == 13 || NumTiles == NUM_ENTITY_STYLES;
		if(pName[0] == '\0' || !KnownLayout || !ValidColor(Entry["background"]) || Entry["overlay"].type != json_integer ||
			std::any_of(m_vPresets.begin(), m_vPresets.end(), [&](const auto &Other) { return str_utf8_comp_nocase(pName, Other.m_Name.c_str()) == 0; }))
		{
			m_Source.reset();
			continue;
		}

		CEntityPreset Preset;
		Preset.m_Name = pName;
		Preset.m_Background = (unsigned)Entry["background"].u.integer;
		Preset.m_Overlay = (int)std::clamp<json_int_t>(Entry["overlay"].u.integer, 0, 100);
		bool Valid = true;
		for(int TileIndex = 0; TileIndex < NumTiles; ++TileIndex)
		{
			const auto &Tile = Tiles[TileIndex];
			if(Tile.type != json_array || json_array_length(&Tile) != 3 || Tile[0].type != json_string ||
				Tile[1].type != json_integer || Tile[1].u.integer < -1 || Tile[1].u.integer > std::numeric_limits<int>::max() || !ValidColor(Tile[2]))
			{
				Valid = false;
				break;
			}
			// Presets with one entrance style stored the exit and checkpoint at 11 and 12.
			const int Slot = NumTiles == 13 && TileIndex >= BLUE_TELE_SLOT ? TileIndex + 1 : TileIndex;
			Preset.m_aTiles[Slot] = {json_string_get(&Tile[0]), json_int_get(&Tile[1]), (unsigned)Tile[2].u.integer};
		}
		if(!Valid)
		{
			m_Source.reset();
			continue;
		}
		// Older presets either toggled all teleporters together or shared one entrance style.
		const auto &aDefaults = m_vPresets.front().m_aTiles;
		if(NumTiles <= RED_TELE_SLOT && Entry["tele"].type == json_boolean && json_boolean_get(&Entry["tele"]))
			std::copy(aDefaults.begin() + RED_TELE_SLOT, aDefaults.end(), Preset.m_aTiles.begin() + RED_TELE_SLOT);
		if(NumTiles == 13 && !Preset.m_aTiles[RED_TELE_SLOT].m_Image.empty())
		{
			Preset.m_aTiles[BLUE_TELE_SLOT] = Preset.m_aTiles[RED_TELE_SLOT];
			Preset.m_aTiles[BLUE_TELE_SLOT].m_Color = aDefaults[BLUE_TELE_SLOT].m_Color;
		}
		m_vPresets.push_back(std::move(Preset));
	}
}

bool CRClient::CEntityPresets::Save(IStorage *pStorage, std::vector<CEntityPreset> vUpdated)
{
	// Never replace a file we could not fully read or that changed since the last refresh.
	if(!m_Source || ReadEntityPresets(pStorage) != m_Source)
		return false;

	CJsonStringWriter Json;
	Json.BeginArray();
	for(const auto &Preset : vUpdated)
	{
		if(Preset.m_Builtin)
			continue;
		Json.BeginObject();
		Json.WriteAttribute("name");
		Json.WriteStrValue(Preset.m_Name.c_str());
		Json.WriteAttribute("background");
		Json.WriteIntValue(Preset.m_Background);
		Json.WriteAttribute("overlay");
		Json.WriteIntValue(Preset.m_Overlay);
		Json.WriteAttribute("tiles");
		Json.BeginArray();
		for(const auto &Tile : Preset.m_aTiles)
		{
			Json.BeginArray();
			Json.WriteStrValue(Tile.m_Image.c_str());
			Json.WriteIntValue(Tile.m_Rule);
			Json.WriteIntValue(Tile.m_Color);
			Json.EndArray();
		}
		Json.EndArray();
		Json.EndObject();
	}
	Json.EndArray();
	std::string Data = Json.GetOutputString();
	char aTemp[IO_MAX_PATH_LENGTH];
	IStorage::FormatTmpPath(aTemp, sizeof(aTemp), ENTITY_PRESETS_FILE);
	IOHANDLE File = pStorage->OpenFile(aTemp, IOFLAG_WRITE, IStorage::TYPE_SAVE);
	if(!File)
		return false;
	const bool Written = io_write(File, Data.data(), Data.size()) == Data.size();
	if(io_close(File) != 0 || !Written || !pStorage->RenameFile(aTemp, ENTITY_PRESETS_FILE, IStorage::TYPE_SAVE))
	{
		pStorage->RemoveFile(aTemp, IStorage::TYPE_SAVE);
		return false;
	}
	m_Source = std::move(Data);
	m_vPresets = std::move(vUpdated);
	return true;
}

namespace
{
	IGraphics::CTextureHandle LoadTileset(IGraphics *pGraphics, const char *pName)
	{
		char aPath[IO_MAX_PATH_LENGTH];
		str_format(aPath, sizeof(aPath), "mapres/%s.png", pName);
		CImageInfo Image;
		if(!pGraphics->LoadPng(Image, aPath, IStorage::TYPE_ALL))
			return {};
		if(!pGraphics->CheckImageDivisibility(aPath, Image, 16, 16, false))
		{
			Image.Free();
			return {};
		}
		const int Flags = pGraphics->TextureLoadFlags() | (pGraphics->HasTextureArraysSupport() ? IGraphics::TEXLOAD_NO_2D_TEXTURE : 0);
		return pGraphics->LoadTextureRawMove(Image, Flags, aPath);
	}

	int TeleReference(int Type)
	{
		switch(Type)
		{
		case TILE_TELECHECKINEVIL:
			return TILE_TELEINEVIL;
		case TILE_TELECHECKIN:
			return TILE_TELEIN;
		case TILE_TELECHECKOUT:
			return TILE_TELEOUT;
		default:
			return Type;
		}
	}

	std::unique_ptr<CTile[]> TakeTiles(CLayerTiles &Layer)
	{
		return std::unique_ptr<CTile[]>(std::exchange(Layer.m_pTiles, nullptr));
	}

	std::unique_ptr<CTile[]> MakeTiles(CLayerTiles &Game, const CRClient::CEntityStyle &Style, int Reference, CAutomapper &Mapper, const CTeleTile *pTele)
	{
		CLayerTiles Tiles(nullptr, Game.m_Width, Game.m_Height);
		const int TileCount = Game.m_Width * Game.m_Height;
		int Brush = Style.m_AutoRule < 0 ? 1 : Mapper.BrushTile(Style.m_AutoRule);
		// Preserve distinct entrance and checkpoint symbols from the tele atlas.
		const bool UseTeleType = pTele && (Style.m_AutoRule < 0 || Brush == TILE_AIR);
		// Client-only references are painted first, since the editor cannot filter them.
		if(Reference >= (int)std::size(AUTOMAP_REFERENCE_NAMES) && Brush == TILE_AIR)
			Brush = Style.m_Index;
		if(Brush != TILE_AIR)
		{
			for(int Pos = 0; Pos < TileCount; ++Pos)
			{
				if(Game.m_pTiles[Pos].m_Index != Style.m_Index)
					continue;
				Tiles.m_pTiles[Pos].m_Index = UseTeleType ? pTele[Pos].m_Type : Brush;
				Tiles.m_pTiles[Pos].m_Flags = Game.m_pTiles[Pos].m_Flags & (TILEFLAG_ROTATE | TILEFLAG_XFLIP | TILEFLAG_YFLIP);
			}
		}
		if(Style.m_AutoRule < 0)
			return TakeTiles(Tiles);

		Mapper.Proceed(&Tiles, &Game, Brush == TILE_AIR ? Reference : -1, Style.m_AutoRule, 1);
		bool HasTiles = false;
		for(int Pos = 0; Pos < TileCount; ++Pos)
		{
			const int Index = Game.m_pTiles[Pos].m_Index;
			if(Index == Style.m_Index)
				HasTiles |= Tiles.m_pTiles[Pos].m_Index != TILE_AIR;
			else if(pTele || Index != TILE_AIR)
				Tiles.m_pTiles[Pos] = {};
		}
		return HasTiles ? TakeTiles(Tiles) : nullptr;
	}
} // namespace

FCallbackEntityStyle CRClient::CreateEntityStyleCallback(ERenderType Type)
{
	if(Type == RENDERTYPE_BACKGROUND)
		UnloadEntityTextures();
	if(g_Config.m_RcEntitiesEnabled == 0 || (Type != RENDERTYPE_BACKGROUND && Type != RENDERTYPE_FOREGROUND))
		return {};

	if(std::none_of(ms_aEntityStyles.begin(), ms_aEntityStyles.end(), [](const auto &Style) { return Style.m_aImage[0] != '\0'; }))
		return {};

	return [this, vThrough = std::vector<uint8_t>{}, Rules = std::map<std::string, CAutomapper>{}](
		       CRenderLayerEntityBase &Layer, const CMapItemLayerTilemap &Tilemap) mutable {
		std::vector<CEntityLayer> vLayers;
		const bool Tele = (Tilemap.m_Flags & TILESLAYERFLAG_TELE) != 0;
		const bool Front = (Tilemap.m_Flags & TILESLAYERFLAG_FRONT) != 0;
		IMap *pMap = Layers()->Map();
		const auto *pData = pMap->GetData(Layer.GetDataIndex());
		if(!pData)
			return vLayers;
		const auto *pTele = Tele ? static_cast<const CTeleTile *>(pData) : nullptr;
		const auto *pSource = Tele ? nullptr : static_cast<const CTile *>(pData);
		const bool GameLayer = !Tele && !Front;
		if(GameLayer && g_Config.m_RcEntitiesHookthrough[0] != '\0')
			vThrough = CRenderLayerEntityGame::HookthroughMask(pMap, Tilemap, Layers()->FrontLayer(), pSource);

		CLayerTiles Game(nullptr, Tilemap.m_Width, Tilemap.m_Height);
		const int TileCount = Tilemap.m_Width * Tilemap.m_Height;
		bool aPresent[256] = {};
		bool HideThrough = false;
		for(int Pos = 0; Pos < TileCount; ++Pos)
		{
			CTile &Tile = Game.m_pTiles[Pos];
			if(pTele)
				Tile.m_Index = TeleReference(pTele[Pos].m_Type);
			else
				Tile = pSource[Pos];

			if(!Tele && (size_t)Pos < vThrough.size() && vThrough[Pos])
			{
				// Replace the wall, keeping directional arrows and adjacent legacy markers.
				if(!Front)
					Tile.m_Index = TILE_THROUGH_CUT;
				else if(Tile.m_Index == TILE_THROUGH_CUT || Tile.m_Index == TILE_THROUGH_ALL)
				{
					Tile = {};
					HideThrough = true;
				}
			}
			aPresent[Tile.m_Index] = true;
		}

		bool aReplaced[256] = {};
		for(size_t Slot = 0; Slot < ms_aEntityStyles.size(); ++Slot)
		{
			const auto &[Index, aImage, Rule, Color] = ms_aEntityStyles[Slot];
			if(aImage[0] == '\0' || !aPresent[Index] || Tele != IsValidTeleTile(Index) || std::strpbrk(aImage, "/\\:"))
				continue;

			auto &Mapper = Rules.try_emplace(aImage, nullptr).first->second;
			if(Rule >= 0 && !Mapper.IsLoaded())
				Mapper.LoadFromStorage(aImage, Storage());
			if(Rule >= Mapper.ConfigNamesNum())
			{
				log_warn("entities", "Missing auto rule for '%s'", aImage);
				continue;
			}

			auto [TextureIt, NewTexture] = m_EntityTextures.try_emplace(aImage);
			auto &Texture = TextureIt->second;
			if(NewTexture)
				Texture = LoadTileset(Graphics(), aImage);
			if(!Texture.IsValid() || Texture.IsNullTexture())
				continue;

			auto pTiles = MakeTiles(Game, ms_aEntityStyles[Slot], Slot + 1, Mapper, pTele);
			if(!pTiles)
				continue;

			vLayers.push_back({std::move(pTiles), Texture, &Color});
			aReplaced[Index] = true;
		}

		if(GameLayer && !aReplaced[TILE_THROUGH_CUT])
			vThrough.clear();
		if(vLayers.empty() && !HideThrough)
			return vLayers;

		// Hide only successfully painted tiles. Keep the original symbols if a style failed.
		for(int Pos = 0; Pos < TileCount; ++Pos)
		{
			CTile &Tile = Game.m_pTiles[Pos];
			if(aReplaced[Tile.m_Index])
				Tile = {};
			else if(pTele)
				Tile.m_Index = pTele[Pos].m_Type;
			else if(GameLayer)
				Tile = pSource[Pos];
		}
		Layer.SetRenderTiles({TakeTiles(Game)});
		return vLayers;
	};
}

void CRClient::UnloadEntityTextures()
{
	for(auto &[Name, Texture] : m_EntityTextures)
		Graphics()->UnloadTexture(&Texture);
	m_EntityTextures.clear();
}
