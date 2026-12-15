#include "stdafx.h"
#include "uizonemap.h"

#include "InfoPortion.h"
#include "Pda.h"

#include "Grenade.h"
#include "level.h"
#include "game_cl_base.h"

#include "actor.h"
#include "ai_space.h"
#include "game_graph.h"

#include "ui/UIMap.h"
#include "ui/UIXmlInit.h"
#include "ui/UIHelper.h"
#include "ui/UIInventoryUtilities.h"
//////////////////////////////////////////////////////////////////////////

CUIZoneMap::CUIZoneMap()
	: m_current_map_idx(u8(-1)),
	  visible(true),
	  m_kt_under(false)
{
	disabled = false;
}

CUIZoneMap::~CUIZoneMap()
{
}

void CUIZoneMap::Init()
{
	CUIXml uiXml;
	uiXml.Load(CONFIG_PATH, UI_PATH, "zone_map.xml");

	CUIXmlInit xml_init;
	xml_init.InitStatic(uiXml, "minimap:background", 0, &m_background);
	xml_init.InitWindow(uiXml, "minimap:level_frame", 0, &m_clipFrame);
	xml_init.InitStatic(uiXml, "minimap:center", 0, &m_center);

	m_clock_wnd = UIHelper::CreateStatic(uiXml, "minimap:clock_wnd", &m_background);

	BOOL bRotate = uiXml.ReadAttribInt("minimap:level_frame", 0, "rotate", TRUE);
	BOOL bRounded = uiXml.ReadAttribInt("minimap:level_frame", 0, "rounded", TRUE);
	BOOL bAspect = uiXml.ReadAttribInt("minimap:level_frame", 0, "aspect", TRUE);
	int ratioMode = uiXml.ReadAttribInt("minimap:level_frame", 0, "ratio_mode", 0);
	u32 color = xml_init.GetColor(uiXml, "minimap:level_frame", 0, 0xff);

	m_activeMap = xr_new<CUIMiniMap>();
	m_activeMap->SetRounded(bRounded);
	m_activeMap->SetRotate(bRotate);
	m_activeMap->SetTextureColor(color);
	m_clipFrame.AttachChild(m_activeMap);
	m_activeMap->SetAutoDelete(true);

	m_activeMap->EnableHeading(true);
	xml_init.InitStatic(uiXml, "minimap:compass", 0, &m_compass);
	m_background.AttachChild(&m_compass);

	m_clipFrame.AttachChild(&m_center);

	m_Counter_text.SetText("");
	visible = true;

	Fvector2 sz_k = m_clipFrame.GetWndSize();
	Fvector2 sz = sz_k;
	{
		float k = bAspect ? UI().get_current_kx() : 1;

		switch (ratioMode)
		{
			case 1:

				// Longreed 19/02/2023: Fix scaling mini map
				if (bRounded)
				{
					sz.x = sz.x < sz.y ? sz.x : sz.y;
					sz.y = sz.x;
				}
				else
				{
					sz.x *= k;
				}

				sz.x *= UI_BASE_HEIGHT;
				sz.y *= UI_BASE_HEIGHT;

				break;
				// Longreed: End

			default:
				sz.y *= UI_BASE_HEIGHT * k;
				sz.x = sz.y / k;
				break;
		}

		m_clipFrame.SetWndSize(sz);

		Fvector2 p = m_clipFrame.GetWndPos();
		p.mul(UI_BASE_HEIGHT);
		m_clipFrame.SetWndPos(p);

		m_background.SetHeight(m_background.GetHeight() * UI_BASE_HEIGHT);
		m_background.SetWidth(m_background.GetHeight() * k);
	}

	Fvector2 map_center;
	m_clipFrame.GetWndRect().getcenter(map_center);
	m_background.SetWndPos(map_center);

	Fvector2 cp;
	cp.x = m_clipFrame.GetWidth() / 2.0f;
	cp.y = m_clipFrame.GetHeight() / 2.0f;
	m_center.SetWndPos(cp);

	Fvector2 rel_pos = m_compass.GetWndPos();
	rel_pos.mul(m_background.GetWndSize());
	m_compass.SetWndPos(rel_pos);

	rel_pos = m_clock_wnd->GetWndPos();
	rel_pos.mul(m_background.GetWndSize());
	m_clock_wnd->SetWndPos(rel_pos);

	if (IsGameTypeSingle())
	{
		xml_init.InitStatic(uiXml, "minimap:static_counter", 0, &m_Counter);
		m_background.AttachChild(&m_Counter);
		xml_init.InitTextWnd(uiXml, "minimap:static_counter:text_static", 0, &m_Counter_text);
		m_Counter.AttachChild(&m_Counter_text);

		rel_pos = m_Counter.GetWndPos();
		rel_pos.mul(m_background.GetWndSize());
		m_Counter.SetWndPos(rel_pos);
	}
}

void CUIZoneMap::Render()
{
	if (!visible || disabled)
		return;

	m_clipFrame.Draw();
	m_background.Draw();
}

void CUIZoneMap::Update()
{
	if (disabled)
		return;

	CActor* pActor = smart_cast<CActor*>(Level().CurrentViewEntity());
	if (!pActor) return;

	if (!(Device.dwFrame % 20) && IsGameTypeSingle())
	{
		string16 text_str;
		xr_strcpy(text_str, sizeof(text_str), "");

		CPda* pda = pActor->GetPDA();
		if (pda)
		{
			u32 cn = pda->ActiveContactsNum();
			if (cn > 0)
			{
				xr_sprintf(text_str, sizeof(text_str), "%d", cn);
			}
		}
		m_Counter_text.SetText(text_str);
	}

	UpdateRadar(Device.vCameraPosition);

	float h, p;
	Device.vCameraDirection.getHP(h, p);
	SetHeading(-h);

	m_clock_wnd->TextItemControl()->SetText(
		InventoryUtilities::GetGameTimeAsString(InventoryUtilities::etpTimeToMinutes).c_str());
}

void CUIZoneMap::SetHeading(float angle)
{
	if (m_activeMap->Rotate())
		m_activeMap->SetHeading(angle);
	m_compass.SetHeading(angle);
};

void CUIZoneMap::UpdateRadar(Fvector pos)
{
	m_clipFrame.Update();
	m_background.Update();
	// seamless world (kt): the actor walked onto another level of the world - its map, its coordinates
	if (Level().kt_location_name() != m_kt_location) SetupCurrentMap();
	kt_under(pos);
	// #583: the world's pictures round the actor, not under the ground (the location's underground picture alone)
	if (g_kt_chunk.active) m_activeMap->kt_world(pos, !m_kt_under);
	pos.sub(Level().kt_level_offset(*m_kt_location));
	m_activeMap->SetActivePoint(pos);
}

// seamless world (kt): the passages under the ground of our seams (a collector, a tunnel) have no
// sector of their own, so the game's [sub_level_map] cannot switch the minimap there. The boxes of the
// world (x0, y0, z0, x1, y1, z1 - the world's coordinates) of [kt_minimap_under] in game.ltx (the mod's
// mod_game_kt_world_map.ltx) do it: while the actor is in one, the map shown takes the picture
// <texture>#u of its level - the passage as it is, the ground over it far back - if the mod has one.
static xr_vector<Fbox>& kt_under_boxes()
{
	static xr_vector<Fbox> boxes;
	static bool read = false;
	if (read) return boxes;
	read = true;
	if (!pGameIni->section_exist("kt_minimap_under")) return boxes;
	CInifile::Sect& section = pGameIni->r_section("kt_minimap_under");
	for (const auto& item : section.Data)
	{
		Fbox b;
		Fvector a, c;
		if (item.second.size() && sscanf(item.second.c_str(), "%f,%f,%f,%f,%f,%f", &a.x, &a.y, &a.z, &c.x, &c.y, &c.z) == 6)
		{
			b.invalidate();
			b.modify(a);
			b.modify(c);
			boxes.push_back(b);
		}
		else
			Msg("! [kt_minimap_under] %s: six numbers wanted", item.first.c_str());
	}
	return boxes;
}

void CUIZoneMap::kt_under(const Fvector& world)
{
	bool under = false;
	for (const Fbox& b : kt_under_boxes())
		if (b.contains(world)) { under = true; break; }
	if (under == m_kt_under) return;
	string_path texture, file;
	xr_sprintf(texture, "%s#u", m_activeMap->m_texture.c_str());
	if (under && !FS.exist(file, "$game_textures$", texture, ".dds")) return; // no such picture: the level's own stays
	m_kt_under = under;
	m_activeMap->InitTextureEx(under ? texture : m_activeMap->m_texture.c_str(), m_activeMap->m_shader_name.c_str());
}

// seamless world (kt), the probe of #191: pixels from the centre of the minimap's circle to where the
// actor really is on the map as it is drawn now (its window, his position) - 0 0 when the map follows
// him; then pixels from the map's heading pivot (spots and the task pointer stand around it) to that
// same place; 1 when the actor is within the map's bound rect, and the map's level. A map left where it
// was gives the first, a pivot of another map the second.
shared_str CUIZoneMap::kt_pictures_probe()
{
	return m_activeMap->kt_pictures_probe();
}

shared_str CUIZoneMap::kt_probe()
{
	Frect map_abs;
	m_activeMap->GetAbsoluteRect(map_abs);
	Fvector p = Device.vCameraPosition;
	p.sub(Level().kt_level_offset(*m_kt_location));
	const Fvector2 real = Fvector2().set(p.x, p.z);
	const Fvector2 on_map = m_activeMap->ConvertRealToLocalNoTransform(real, m_activeMap->BoundRect());
	Fvector2 actor = on_map;
	actor.add(map_abs.lt);
	Fvector2 centre;
	m_activeMap->WorkingArea().getcenter(centre);
	const Fvector2 pivot = m_activeMap->GetStaticItem()->GetHeadingPivot();
	Fvector2 inside_test = real;
	const bool inside = !!m_activeMap->BoundRect().in(inside_test);
	string256 s;
	xr_sprintf(s, "%.1f %.1f %.1f %d %s", actor.x - centre.x, actor.y - centre.y, pivot.distance_to(on_map),
	           inside ? 1 : 0, m_kt_location.c_str());
	return shared_str(s);
}

bool CUIZoneMap::ZoomIn()
{
	return true;
}

bool CUIZoneMap::ZoomOut()
{
	return true;
}

void CUIZoneMap::SetupCurrentMap()
{
	// seamless world (kt): the map of the level of the world the actor stands on
	m_kt_location = Level().kt_location_name();
	m_activeMap->Initialize(m_kt_location, "hud\\default");
	m_kt_under = false; // the picture of the level itself again (kt_under)

	Frect r;
	m_clipFrame.GetAbsoluteRect(r);
	m_activeMap->WorkingArea().set(r);

	Fvector2 wnd_size;
	float zoom_factor = float(m_clipFrame.GetWidth()) / 100.0f;

	LPCSTR ln = m_kt_location.c_str();
	if (pGameIni->section_exist(ln))
	{
		if (pGameIni->line_exist(ln, "minimap_zoom"))
			zoom_factor *= pGameIni->r_float(ln, "minimap_zoom");
	}
	else if (g_pGameLevel->pLevel->section_exist("minimap_zoom"))
	{
		zoom_factor *= g_pGameLevel->pLevel->r_float("minimap_zoom", "value");
	}
	wnd_size.x = m_activeMap->BoundRect().width() * zoom_factor;
	wnd_size.y = m_activeMap->BoundRect().height() * zoom_factor;
	m_activeMap->SetWndSize(wnd_size);
}

void CUIZoneMap::OnSectorChanged(int sector)
{
	if (!g_pGameLevel->pLevel->section_exist("sub_level_map"))
		return;
	u8 map_idx = u8(-1);
	string64 s_sector;
	xr_sprintf(s_sector, "%d", sector);

	if (!g_pGameLevel->pLevel->line_exist("sub_level_map", s_sector))
		return;

	map_idx = g_pGameLevel->pLevel->r_u8("sub_level_map", s_sector);
	if (m_current_map_idx == map_idx)
		return;

	m_current_map_idx = map_idx;

	string_path sub_texture;
	xr_sprintf(sub_texture, "%s#%d", m_activeMap->m_texture.c_str(), m_current_map_idx);

	if (map_idx == u8(-1))
		xr_sprintf(sub_texture, "%s", m_activeMap->m_texture.c_str());

	m_activeMap->InitTextureEx(sub_texture, m_activeMap->m_shader_name.c_str());
}

void CUIZoneMap::Counter_ResetClrAnimation()
{
	m_Counter_text.ResetColorAnimation();
}
