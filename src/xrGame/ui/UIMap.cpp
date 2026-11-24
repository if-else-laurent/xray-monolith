#include "stdafx.h"
#include "../level.h"
#include "../map_location.h"
#include "../map_manager.h"
#include "../map_spot.h"
#include "UIMap.h"
#include "UIMapWnd.h"
#include "../../xrEngine/xr_input.h"		//remove me !!!

const u32 activeLocalMapColor = 0xffffffff; //0xffc80000;
const u32 inactiveLocalMapColor = 0xffffffff; //0xff438cd1;
const u32 ourLevelMapColor = 0xffffffff;


CUICustomMap::CUICustomMap()
{
	m_BoundRect_.set(0, 0, 0, 0);
	SetWindowName("map");
	m_flags.zero();
	SetPointerDistance(0.0f);
}

void CUICustomMap::Initialize(shared_str name, LPCSTR sh_name)
{
	CInifile* levelIni = NULL;
	if (name == g_pGameLevel->name())
		levelIni = g_pGameLevel->pLevel;
	else
	{
		string_path map_cfg_fn;
		string_path fname;
		strconcat(sizeof(fname), fname, name.c_str(), "\\level.ltx");
		FS.update_path(map_cfg_fn, "$game_levels$", fname);
		levelIni = xr_new<CInifile>(map_cfg_fn);
	}

	if (levelIni->section_exist("level_map"))
	{
		Init_internal(name, *levelIni, "level_map", sh_name);
	}
	else
	{
		Msg("! default LevelMap used for level[%s]", name.c_str());
		Init_internal(name, *pGameIni, "def_map", sh_name);
		m_name = name;
	}
	if (levelIni != g_pGameLevel->pLevel)
		xr_delete(levelIni);
}

CUICustomMap::~CUICustomMap()
{
}

void CUICustomMap::Update()
{
	SetPointerDistance(0.0f);
	if (!Locked())
		UpdateSpots();

	CUIStatic::Update();
}

void CUICustomMap::Draw()
{
	UI().PushScissor(WorkingArea());
	CUIStatic::Draw();
	UI().PopScissor();
}


void CUICustomMap::Init_internal(const shared_str& name, CInifile& pLtx, const shared_str& sect_name, LPCSTR sh_name)
{
	m_name = name;
	Fvector4 tmp;

	m_texture = pLtx.r_string(sect_name, "texture");
	m_shader_name = sh_name;
	tmp = pLtx.r_fvector4(sect_name, "bound_rect");

	if (!Heading())
	{
		tmp.x *= UI().get_current_kx();
		tmp.z *= UI().get_current_kx();
	}

	m_BoundRect_.set(tmp.x, tmp.y, tmp.z, tmp.w);

	Fvector2 sz;
	m_BoundRect_.getsize(sz);
	CUIStatic::SetWndSize(sz);
	CUIStatic::SetWndPos(Fvector2().set(0, 0));
	CUIStatic::InitTextureEx(m_texture.c_str(), m_shader_name.c_str());

	SetStretchTexture(true);
}

void rotation_(float x, float y, const float angle, float& x_, float& y_, float kx)
{
	float _sc = _cos(angle);
	float _sn = _sin(angle);
	x_ = x * _sc + y * _sn;
	y_ = y * _sc - x * _sn;
	x_ *= kx;
}

Fvector2 CUICustomMap::ConvertLocalToReal(const Fvector2& src, Frect const& bound_rect)
{
	Fvector2 res;
	res.x = bound_rect.lt.x + src.x / GetCurrentZoom().x;
	res.y = bound_rect.height() + bound_rect.lt.y - src.y / GetCurrentZoom().x;

	return res;
}

Fvector2 CUICustomMap::ConvertRealToLocal(const Fvector2& src, bool for_drawing)
// meters->pixels (relatively own left-top pos)
{
	Fvector2 res;
	if (!Heading())
	{
		Frect bound_rect = BoundRect();
		bound_rect.x1 /= UI().get_current_kx();
		bound_rect.x2 /= UI().get_current_kx();
		res = ConvertRealToLocalNoTransform(src, bound_rect);
		res.x *= UI().get_current_kx();
	}
	else
	{
		Fvector2 heading_pivot = GetStaticItem()->GetHeadingPivot();

		res = ConvertRealToLocalNoTransform(src, BoundRect());
		res.sub(heading_pivot);
		rotation_(res.x, res.y, GetHeading(), res.x, res.y, for_drawing ? UI().get_current_kx() : 1.0f);

		res.add(heading_pivot);
	};
	return res;
}

Fvector2 CUICustomMap::ConvertRealToLocalNoTransform(const Fvector2& src, Frect const& bound_rect)
// meters->pixels (relatively own left-top pos)
{
	Fvector2 res;
	res.x = (src.x - bound_rect.lt.x) * GetCurrentZoom().x;
	res.y = (bound_rect.height() - (src.y - bound_rect.lt.y)) * GetCurrentZoom().x;

	return res;
}

//position and heading for drawing pointer to src pos
bool CUICustomMap::GetPointerTo(const Fvector2& src, float item_radius, Fvector2& pos, float& heading)
{
	Frect clip_rect_abs = WorkingArea(); //absolute rect coords
	Frect map_rect_abs;
	GetAbsoluteRect(map_rect_abs);

	Frect rect;
	BOOL res = rect.intersection(clip_rect_abs, map_rect_abs);
	if (!res) return false;

	rect = clip_rect_abs;
	rect.sub(map_rect_abs.lt.x, map_rect_abs.lt.y);

	Fbox2 f_clip_rect_local;
	f_clip_rect_local.set(rect.x1, rect.y1, rect.x2, rect.y2);

	Fvector2 f_center;
	f_clip_rect_local.getcenter(f_center);

	Fvector2 f_dir, f_src;

	f_src.set(src.x, src.y);
	f_dir.sub(f_center, f_src);
	f_dir.normalize_safe();
	Fvector2 f_intersect_point;
	res = f_clip_rect_local.Pick2(f_src, f_dir, f_intersect_point);
	if (!res)
		return false;


	heading = -f_dir.getH();

	f_intersect_point.mad(f_intersect_point, f_dir, item_radius);

	pos.set(iFloor(f_intersect_point.x), iFloor(f_intersect_point.y));
	return true;
}


void CUICustomMap::FitToWidth(float width)
{
	float k = m_BoundRect_.width() / m_BoundRect_.height();
	float w = width;
	float h = width / k;
	SetWndRect(Frect().set(0.0f, 0.0f, w, h));
}

void CUICustomMap::FitToHeight(float height)
{
	float k = m_BoundRect_.width() / m_BoundRect_.height();
	float h = height;
	float w = k * height;

	SetWndRect(Frect().set(0.0f, 0.0f, w, h));
}


void CUICustomMap::OptimalFit(const Frect& r)
{
	if ((BoundRect().height() / r.height()) < (BoundRect().width() / r.width()))
		FitToHeight(r.height());
	else
		FitToWidth(r.width());
}

// try to positioning clipRect center to vNewPoint
void CUICustomMap::SetActivePoint(const Fvector& vNewPoint)
{
	Fvector2 pos;
	pos.set(vNewPoint.x, vNewPoint.z);
	Frect bound = BoundRect();
	// Seamless world (kt): the actor's location is the level of the world graph, and our land between
	// levels (Meadow tube 1 is Cordon's, x 580 against its map's 415) lies outside that level's map.
	// Returning there left the map and its pivot where they were - after a change of location, the
	// pivot of the previous map: the task pointer is put around the pivot, so it hung mid-screen (#191).
	// The map is moved under the actor wherever he is; Draw leaves out the picture there.
	if (FALSE == bound.in(pos) && !Level().kt_level_in_world(*MapName())) return;

	Fvector2 pos_on_map = ConvertRealToLocalNoTransform(pos, BoundRect());
	Frect map_abs_rect;
	GetAbsoluteRect(map_abs_rect);
	Fvector2 pos_abs;

	pos_abs.set(map_abs_rect.lt);
	pos_abs.add(pos_on_map);

	Fvector2 clip_center;
	WorkingArea().getcenter(clip_center);
	clip_center.sub(pos_abs);
	MoveWndDelta(clip_center);
	SetHeadingPivot(pos_on_map, Fvector2().set(0, 0), false);
}

bool CUICustomMap::IsRectVisible(Frect r)
{
	Fvector2 pos;
	GetAbsolutePos(pos);
	r.add(pos.x, pos.y);

	return !!WorkingArea().intersected(r);
}

bool CUICustomMap::NeedShowPointer(Frect r)
{
	Frect map_visible_rect = WorkingArea();
	map_visible_rect.shrink(5, 5);
	Fvector2 pos;
	GetAbsolutePos(pos);
	r.add(pos.x, pos.y);

	return !map_visible_rect.intersected(r);
}

void CUICustomMap::SendMessage(CUIWindow* pWnd, s16 msg, void* pData)
{
	CUIWndCallback::OnEvent(pWnd, msg, pData);
}

bool CUIGlobalMap::OnMouseAction(float x, float y, EUIMessages mouse_action)
{
	if (inherited::OnMouseAction(x, y, mouse_action)) return true;
	if (mouse_action == WINDOW_MOUSE_MOVE && (FALSE == pInput->iGetAsyncBtnState(0)))
	{
		if (MapWnd())
		{
			MapWnd()->Hint(MapName());
			return true;
		}
	}
	return false;
}


CUIGlobalMap::CUIGlobalMap(CUIMapWnd* pMapWnd)
{
	m_mapWnd = pMapWnd;
	m_minZoom = 1.f;
	Show(false);
}


CUIGlobalMap::~CUIGlobalMap()
{
}

void CUIGlobalMap::Initialize()
{
	Init_internal("global_map", *pGameIni, "global_map", "hud\\default");
}

void CUIGlobalMap::Init_internal(const shared_str& name, CInifile& pLtx, const shared_str& sect_name, LPCSTR sh_name)
{
	inherited::Init_internal(name, pLtx, sect_name, sh_name);
	//	Fvector2 size = CUIStatic::GetWndSize();
	SetMaxZoom(pLtx.r_float(m_name, "max_zoom"));
}

void CUIGlobalMap::Update()
{
	xrCriticalSectionGuard guard(csUi);
	for (WINDOW_LIST_it it = m_ChildWndList.begin(); m_ChildWndList.end() != it; ++it)
	{
		CUICustomMap* m = smart_cast<CUICustomMap*>(*it);
		if (!m) continue;
		m->DetachAll();
	}
	inherited::Update();
}


// seamless world (kt): the levels' maps of the world overlap - a seam's joint strip is opaque in every
// picture of it (the minimap shows one picture) - and each level's map drew its spots right after its
// own picture, so the picture of a level drawn later covered the actor's and his companions' spots on
// the level drawn before it (#389, m1). In the world all the pictures go first, then all the spots.
void CUIGlobalMap::Draw()
{
	if (!g_kt_chunk.active)
	{
		inherited::Draw();
		return;
	}
	UI().PushScissor(WorkingArea());
	DrawTexture();
	CUILevelMap::kt_pass = CUILevelMap::ktPicture;
	{
		xrCriticalSectionGuard guard(csUi);
		for (CUIWindow* w : m_ChildWndList)
			if (w && w->IsShown() && !w->GetCustomDraw() && smart_cast<CUILevelMap*>(w))
				w->Draw();
	}
	CUILevelMap::kt_pass = CUILevelMap::ktSpots;
	CUIWindow::Draw();
	CUILevelMap::kt_pass = CUILevelMap::ktAll;
	DrawText();
	UI().PopScissor();
}

void CUIGlobalMap::ClipByVisRect()
{
	Frect r = GetWndRect();
	Frect clip = WorkingArea();
	if (r.x2 < clip.width()) r.x1 += clip.width() - r.x2;
	if (r.y2 < clip.height()) r.y1 += clip.height() - r.y2;
	if (r.x1 > 0.0f) r.x1 = 0.0f;
	if (r.y1 > 0.0f) r.y1 = 0.0f;
	SetWndPos(r.lt);
}

Fvector2 CUIGlobalMap::ConvertRealToLocal(const Fvector2& src, bool for_drawing)
// pixels->pixels (relatively own left-top pos)
{
	Fvector2 res;
	res.x = (src.x - BoundRect().lt.x) * GetCurrentZoom().x;
	res.y = (src.y - BoundRect().lt.y) * GetCurrentZoom().x;
	return res;
}

void CUIGlobalMap::MoveWndDelta(const Fvector2& d)
{
	inherited::MoveWndDelta(d);
	ClipByVisRect();
	m_mapWnd->UpdateScroll();
}

float CUIGlobalMap::CalcOpenRect(const Fvector2& center_point, Frect& map_desired_rect, float tgt_zoom)
{
	Fvector2 new_center_pt;
	// calculate desired rect in new zoom
	map_desired_rect.set(0.0f, 0.0f, BoundRect().width() * tgt_zoom, BoundRect().height() * tgt_zoom);

	// calculate center point in new zoom (center_point is in identity global map space)
	new_center_pt.set(center_point.x * tgt_zoom, center_point.y * tgt_zoom);
	// get vis width & height
	Frect vis_abs_rect = m_mapWnd->ActiveMapRect();
	float vis_w = vis_abs_rect.width();
	float vis_h = vis_abs_rect.height();
	// calculate center delta from vis rect
	Fvector2 delta_pos;
	delta_pos.set(new_center_pt.x - vis_w * 0.5f, new_center_pt.y - vis_h * 0.5f);

	// correct desired rect
	map_desired_rect.sub(delta_pos.x, delta_pos.y);
	// clamp pos by vis rect
	const Frect& r = map_desired_rect;
	Fvector2 np = r.lt;
	if (r.x2 < vis_w) np.x += vis_w - r.x2;
	if (r.y2 < vis_h) np.y += vis_h - r.y2;
	if (r.x1 > 0.0f) np.x = 0.0f;
	if (r.y1 > 0.0f) np.y = 0.0f;
	np.sub(r.lt);
	map_desired_rect.add(np.x, np.y);
	// calculate max way dist
	float dist = 0.f;

	Frect s_rect, t_rect;
	s_rect.div(GetWndRect(), GetCurrentZoom().x, GetCurrentZoom().x);
	t_rect.div(map_desired_rect, tgt_zoom, tgt_zoom);

	Fvector2 cpS, cpT;
	s_rect.getcenter(cpS);
	t_rect.getcenter(cpT);

	dist = cpS.distance_to(cpT);

	return dist;
}

CUILevelMap::CUILevelMap(CUIMapWnd* p)
{
	m_mapWnd = p;
	Show(false);
}

CUILevelMap::~CUILevelMap()
{
}

CUILevelMap::EKtPass CUILevelMap::kt_pass = CUILevelMap::ktAll;

void CUILevelMap::Draw()
{
	if (kt_pass == ktPicture)
	{
		UI().PushScissor(WorkingArea());
		DrawTexture();
		UI().PopScissor();
		return;
	}
	if (MapWnd())
	{
		float gmz = MapWnd()->GlobalMap()->GetCurrentZoom().x;
		xrCriticalSectionGuard guard(csUi);
		for (WINDOW_LIST_it it = m_ChildWndList.begin(); m_ChildWndList.end() != it; ++it)
		{
			CMapSpot* sp = smart_cast<CMapSpot*>((*it));
			if (sp)
			{
				if (sp->m_bScale)
				{
					Fvector2 sz = sp->m_originSize;
					float k = gmz;

					if (gmz > sp->m_scale_bounds.y)
						k = sp->m_scale_bounds.y;
					else if (gmz < sp->m_scale_bounds.x)
						k = sp->m_scale_bounds.x;

					sz.mul(k);
					sp->SetWndSize(sz);
				}
				else if (sp->m_scale_bounds.x > 0.0f)
					sp->SetVisible(sp->m_scale_bounds.x < gmz);
			}
		}
	}
	if (kt_pass == ktSpots)
	{
		UI().PushScissor(WorkingArea());
		CUIWindow::Draw();
		DrawText();
		UI().PopScissor();
		return;
	}
	inherited::Draw();
}

void CUILevelMap::Init_internal(const shared_str& name, CInifile& pLtx, const shared_str& sect_name, LPCSTR sh_name)
{
	inherited::Init_internal(name, pLtx, sect_name, sh_name);
	Fvector4 tmp = pGameIni->r_fvector4(MapName(), "global_rect");

	tmp.x *= UI().get_current_kx();
	tmp.z *= UI().get_current_kx();
	m_GlobalRect.set(tmp.x, tmp.y, tmp.z, tmp.w);


#ifdef DEBUG
	float kw = m_GlobalRect.width	()	/	BoundRect().width	();
	float kh = m_GlobalRect.height	()	/	BoundRect().height	();

	if(FALSE==fsimilar(kw,kh,EPS_L))
	{
		Msg(" --incorrect global rect definition for map [%s]  kw=%f kh=%f",*MapName(),kw,kh);
		Msg(" --try x2=%f or  y2=%f",m_GlobalRect.x1+kh*BoundRect().width(), m_GlobalRect.y1+kw*BoundRect().height());
	}
#endif
}


void CUILevelMap::UpdateSpots()
{
	DetachAll();

	//.	if( fsimilar(MapWnd()->GlobalMap()->GetCurrentZoom(),MapWnd()->GlobalMap()->GetMinZoom(),EPS_L ) ) return;

	Frect _r;
	GetAbsoluteRect(_r);

	if (FALSE == MapWnd()->ActiveMapRect().intersected(_r)) return;

	Locations& ls = Level().MapManager().Locations();
	Locations_it it = ls.begin();
	Locations_it it_e = ls.end();

	for (u32 idx = 0; it != it_e; ++it, ++idx)
	{
		if ((*it).actual && MapName() == (*it).location->GetLevelName())
		{
			(*it).location->UpdateLevelMap(this);
		}
	}

	std::stable_sort(m_ChildWndList.begin(), m_ChildWndList.end(),
		[](CUIWindow* a, CUIWindow* b) {
			CMapSpot* sa = smart_cast<CMapSpot*>(a);
			CMapSpot* sb = smart_cast<CMapSpot*>(b);
			int la = sa ? sa->get_location_level() : 0;
			int lb = sb ? sb->get_location_level() : 0;
			return la < lb;
		}
	);
}

Frect CUILevelMap::CalcWndRectOnGlobal()
{
	Frect res;
	CUIGlobalMap* globalMap = MapWnd()->GlobalMap();

	res.lt = globalMap->ConvertRealToLocal(GlobalRect().lt, false);
	res.rb = globalMap->ConvertRealToLocal(GlobalRect().rb, false);
	res.add(globalMap->GetWndPos().x, globalMap->GetWndPos().y);

	return res;
}

void CUILevelMap::Show(bool status)
{
	inherited::Show(status);
}

void CUILevelMap::Update()
{
	CUIGlobalMap* w = MapWnd()->GlobalMap();
	Frect rect;
	Fvector2 tmp;

	tmp = w->ConvertRealToLocal(GlobalRect().lt, false);
	rect.lt = tmp;
	tmp = w->ConvertRealToLocal(GlobalRect().rb, false);
	rect.rb = tmp;

	SetWndRect(rect);

	inherited::Update();

	if (m_bCursorOverWindow)
	{
		// demonized: send pointer to this map into GlobalMap
		MapWnd()->GlobalMap()->hoveredMap = this;

		VERIFY(m_dwFocusReceiveTime>=0);
		if (Device.dwTimeGlobal > (m_dwFocusReceiveTime + 500))
		{
			if (fsimilar(MapWnd()->GlobalMap()->GetCurrentZoom().x, MapWnd()->GlobalMap()->GetMinZoom(), EPS_L))
				MapWnd()->ShowHintStr(this, MapName().c_str());
			else
				MapWnd()->HideHint(this);
		}
	}
}

bool CUILevelMap::OnMouseAction(float x, float y, EUIMessages mouse_action)
{
	if (inherited::OnMouseAction(x, y, mouse_action)) return true;
	if (MapWnd()->GlobalMap()->Locked()) return true;

	if (mouse_action == WINDOW_MOUSE_MOVE && (FALSE == pInput->iGetAsyncBtnState(0)))
	{
		if (MapWnd())
		{
			MapWnd()->Hint(MapName());
			return true;
		}
	}
	return false;
}

void CUILevelMap::SendMessage(CUIWindow* pWnd, s16 msg, void* pData)
{
	inherited::SendMessage(pWnd, msg, pData);

	if (msg == MAP_SHOW_HINT)
	{
		CMapSpot* sp = smart_cast<CMapSpot*>(pWnd);
		VERIFY(sp);
		if (sp)
		{
			MapWnd()->ShowHintSpot(sp);
		}
	}
	else if (msg == MAP_HIDE_HINT)
	{
		MapWnd()->HideHint(pWnd);
	}
	else if (msg == MAP_SELECT_SPOT)
	{
		MapWnd()->SpotSelected(pWnd);
	}
	else if (msg == MAP_SELECT_SPOT2)
	{
		MapWnd()->ActivatePropertiesBox(pWnd);
	}
}

void CUILevelMap::OnFocusLost()
{
	inherited::OnFocusLost();
	MapWnd()->HideHint(this);
}

CUIMiniMap::CUIMiniMap()
{
}

CUIMiniMap::~CUIMiniMap()
{
}

void CUIMiniMap::Init_internal(const shared_str& name, CInifile& pLtx, const shared_str& sect_name, LPCSTR sh_name)
{
	inherited::Init_internal(name, pLtx, sect_name, sh_name);
	//CUIStatic::SetTextureColor(0x7fffffff);
}

void CUIMiniMap::UpdateSpots()
{
	DetachAll();
	Locations& ls = Level().MapManager().Locations();
	for (Locations_it it = ls.begin(); it != ls.end(); ++it)
		(*it).location->UpdateMiniMap(this);
}

void CUIMiniMap::Draw()
{
	if (!IsRounded())
	{
		inherited::Draw();
		return;
	}

	// seamless world (kt, #583): every picture of the world the circle meets, cut to the circle
	if (m_kt_on && g_kt_chunk.active)
	{
		Fvector2 kt_center;
		WorkingArea().getcenter(kt_center);
		kt_draw_pictures(WorkingArea().width() / 2.0f, kt_center, GetHeading(), UI().get_current_kx(),
		                 Fvector2().set(float(Device.dwWidth) / UI_BASE_WIDTH, float(Device.dwHeight) / UI_BASE_HEIGHT));
		CUIWindow::Draw();
		return;
	}

	// seamless world (kt): the actor is off this map's picture (SetActivePoint) - no picture, only spots
	const Fvector2 kt_pivot = m_UIStaticItem.GetHeadingPivot();
	if (kt_pivot.x < 0.f || kt_pivot.y < 0.f || kt_pivot.x > GetWidth() || kt_pivot.y > GetHeight())
	{
		CUIWindow::Draw();
		return;
	}

	u32 segments_count = 20;

	UIRender->SetShader(*m_UIStaticItem.GetShader());
	UIRender->StartPrimitive(segments_count * 3, IUIRender::ptTriList, UI().m_currentPointType);

	u32 color = m_UIStaticItem.GetTextureColor();
	float angle = GetHeading();


	float kx = UI().get_current_kx();

	// clip poly
	sPoly2D S;
	S.resize(segments_count);
	float segment_ang = PI_MUL_2 / segments_count;
	float pt_radius = WorkingArea().width() / 2.0f;
	Fvector2 center;
	WorkingArea().getcenter(center);

	float tt_radius = pt_radius / GetWidth();
	float k_tt_height = GetWidth() / GetHeight();

	Fvector2 tt_offset;
	tt_offset.set(m_UIStaticItem.vHeadingPivot);
	tt_offset.x /= GetWidth();
	tt_offset.y /= GetHeight();

	Fvector2 m_scale_;
	m_scale_.set(float(Device.dwWidth) / UI_BASE_WIDTH, float(Device.dwHeight) / UI_BASE_HEIGHT);

	for (u32 idx = 0; idx < segments_count; ++idx)
	{
		float cosPT = _cos(segment_ang * idx + angle);
		float sinPT = _sin(segment_ang * idx + angle);

		float cosTX = _cos(segment_ang * idx);
		float sinTX = _sin(segment_ang * idx);

		S[idx].pt.set(pt_radius * cosPT * kx, -pt_radius * sinPT);
		S[idx].uv.set(tt_radius * cosTX, -tt_radius * sinTX * k_tt_height);
		S[idx].uv.add(tt_offset);
		S[idx].pt.add(center);

		S[idx].pt.x *= m_scale_.x;
		S[idx].pt.y *= m_scale_.y;
	}

	for (u32 idx = 0; idx < segments_count - 2; ++idx)
	{
		UIRender->PushPoint(S[0 + 0].pt.x, S[0 + 0].pt.y, 0, color, S[0 + 0].uv.x, S[0 + 0].uv.y);
		UIRender->PushPoint(S[idx + 2].pt.x, S[idx + 2].pt.y, 0, color, S[idx + 2].uv.x, S[idx + 2].uv.y);
		UIRender->PushPoint(S[idx + 1].pt.x, S[idx + 1].pt.y, 0, color, S[idx + 1].uv.x, S[idx + 1].uv.y);
	}

	UIRender->FlushPrimitive();


	//------------
	CUIWindow::Draw(); //draw childs
}

shared_str CUIMiniMap::kt_pictures_probe() const
{
	return m_kt_on && g_kt_chunk.active ? m_kt_drawn : shared_str("");
}

void CUIMiniMap::kt_world(const Fvector& actor_world, bool on)
{
	m_kt_actor.set(actor_world.x, actor_world.z);
	m_kt_on = on;
}

// The pictures of the world, read once a game: the levels of the world (the base and the attached ones) with
// their level.ltx [level_map] texture and bound_rect, moved by their offset; then [kt_minimap_pictures] of
// game.ltx - "name = texture, x0, z0, x1, z1" in the world's coordinates - pictures of our own land, which no
// level's picture covers (the tunnel between Cordon and Darkscape). A texture is loaded when the circle first meets it.
void CUIMiniMap::kt_read_pictures()
{
	m_kt_read = true;
	m_kt_pictures.clear();
	xr_vector<shared_str> levels;
	levels.push_back(g_pGameLevel->name());
	for (u32 i = 0; i < g_kt_chunk.pieces.size(); ++i)
		levels.push_back(shared_str(g_kt_chunk.pieces[i].name));
	for (const shared_str& level : levels)
	{
		CInifile* ini = NULL;
		if (level == g_pGameLevel->name())
			ini = g_pGameLevel->pLevel;
		else
		{
			string_path fname, path;
			strconcat(sizeof(fname), fname, level.c_str(), "\\level.ltx");
			FS.update_path(path, "$game_levels$", fname);
			ini = xr_new<CInifile>(path);
		}
		if (ini->section_exist("level_map") && ini->line_exist("level_map", "texture") && ini->line_exist("level_map", "bound_rect"))
		{
			KtPicture p;
			p.name = level;
			p.texture = ini->r_string("level_map", "texture");
			const Fvector4 b = ini->r_fvector4("level_map", "bound_rect");
			const Fvector off = Level().kt_level_offset(level.c_str());
			p.world.set(b.x + off.x, b.y + off.z, b.z + off.x, b.w + off.z);
			p.loaded = false;
			if (p.world.width() > 0.f && p.world.height() > 0.f)
				m_kt_pictures.push_back(p);
			else
				Msg("! kt minimap: %s [level_map] bound_rect has no area", level.c_str());
		}
		if (ini != g_pGameLevel->pLevel)
			xr_delete(ini);
	}
	if (!pGameIni->section_exist("kt_minimap_pictures"))
		return;
	CInifile::Sect& section = pGameIni->r_section("kt_minimap_pictures");
	for (const auto& item : section.Data)
	{
		LPCSTR value = item.second.c_str();
		string_path texture;
		string64 number;
		if (_GetItemCount(value) != 5)
		{
			Msg("! [kt_minimap_pictures] %s: a texture and four numbers wanted", item.first.c_str());
			continue;
		}
		_GetItem(value, 0, texture);
		const float x0 = (float)atof(_GetItem(value, 1, number)), z0 = (float)atof(_GetItem(value, 2, number));
		const float x1 = (float)atof(_GetItem(value, 3, number)), z1 = (float)atof(_GetItem(value, 4, number));
		if (x1 <= x0 || z1 <= z0)
		{
			Msg("! [kt_minimap_pictures] %s: a texture and four numbers wanted", item.first.c_str());
			continue;
		}
		KtPicture p;
		p.name = item.first;
		p.texture = texture;
		p.world.set(x0, z0, x1, z1);
		p.loaded = false;
		m_kt_pictures.push_back(p);
	}
}

namespace
{
struct KtVertex
{
	Fvector2 pt, uv;
};

// One side of the picture (u or v at limit) cuts the polygon; the points keep their place and the picture's point
// together (Sutherland-Hodgman). The picture beyond 0..1 is not drawn: no texture's addressing is relied on.
u32 kt_clip(const KtVertex* in, u32 n, KtVertex* out, bool v_axis, float limit, bool below)
{
	u32 m = 0;
	for (u32 i = 0; i < n; ++i)
	{
		const KtVertex& a = in[i];
		const KtVertex& b = in[(i + 1) % n];
		const float ca = (v_axis ? a.uv.y : a.uv.x) - limit;
		const float cb = (v_axis ? b.uv.y : b.uv.x) - limit;
		const bool ina = below ? ca <= 0.f : ca >= 0.f;
		const bool inb = below ? cb <= 0.f : cb >= 0.f;
		if (ina)
			out[m++] = a;
		if (ina != inb)
		{
			const float t = ca / (ca - cb);
			out[m].pt.set(a.pt.x + (b.pt.x - a.pt.x) * t, a.pt.y + (b.pt.y - a.pt.y) * t);
			out[m].uv.set(a.uv.x + (b.uv.x - a.uv.x) * t, a.uv.y + (b.uv.y - a.uv.y) * t);
			++m;
		}
	}
	return m;
}
}

// The circle of radius pt_radius (the window's pixels) round the actor: for each picture its rect meets, the
// polygon "circle and the picture" in that picture's coordinates, drawn as a fan in the world's fixed order (the
// location not special). The metres of the circle are those of the location's map (its zoom).
void CUIMiniMap::kt_draw_pictures(float pt_radius, const Fvector2& center, float angle, float kx, const Fvector2& scale)
{
	if (!m_kt_read)
		kt_read_pictures();
	const float zoom = BoundRect().width() > 0.f ? GetWidth() / BoundRect().width() : 0.f;
	string512 drawn;
	u32 count = 0;
	drawn[0] = 0;
	if (zoom > 0.f)
	{
		const u32 segments = 20;
		const float radius = pt_radius / zoom;
		const float step = PI_MUL_2 / segments;
		const u32 color = m_UIStaticItem.GetTextureColor();
		// one fixed world order, the location not special: the circle does not change when the location does
		// (Cordon and Marsh overlap opaquely; "own on top" changed ~15% of the circle at their joint)
		for (KtPicture& p : m_kt_pictures)
			{
				const bool own = p.name == MapName();
				const Frect& r = p.world;
				if (m_kt_actor.x + radius < r.x1 || m_kt_actor.x - radius > r.x2 || m_kt_actor.y + radius < r.y1 ||
					m_kt_actor.y - radius > r.y2)
					continue;
				KtVertex a[32], b[32];
				const float cu = (m_kt_actor.x - r.x1) / r.width(), cv = (r.y2 - m_kt_actor.y) / r.height();
				for (u32 i = 0; i < segments; ++i)
				{
					a[i].pt.set(pt_radius * _cos(step * i + angle) * kx, -pt_radius * _sin(step * i + angle));
					a[i].pt.add(center);
					a[i].pt.x *= scale.x;
					a[i].pt.y *= scale.y;
					a[i].uv.set(cu + radius * _cos(step * i) / r.width(), cv - radius * _sin(step * i) / r.height());
				}
				u32 n = kt_clip(a, segments, b, false, 0.f, false);
				n = kt_clip(b, n, a, false, 1.f, true);
				n = kt_clip(a, n, b, true, 0.f, false);
				n = kt_clip(b, n, a, true, 1.f, true);
				if (n < 3)
					continue;
				// made for the location's own too, though it is drawn through the static item: when the location
				// changes, the old one becomes a neighbour and its texture is already loaded - made then, it cost the
				// frame of the change 55 ms (Garbage -> Cordon, world_test minimap 24.11 on 24a37e75)
				if (!p.loaded)
				{
					p.shader->create(UIRender->UpdateShaderName(p.texture.c_str(), "hud\\default"), p.texture.c_str());
					p.loaded = true;
				}
				// the location's own through its static item: its sector and underground textures stay its own
				UIRender->SetShader(own ? *m_UIStaticItem.GetShader() : *p.shader);
				UIRender->StartPrimitive((n - 2) * 3, IUIRender::ptTriList, UI().m_currentPointType);
				for (u32 i = 0; i + 2 < n; ++i)
				{
					UIRender->PushPoint(a[0].pt.x, a[0].pt.y, 0, color, a[0].uv.x, a[0].uv.y);
					UIRender->PushPoint(a[i + 2].pt.x, a[i + 2].pt.y, 0, color, a[i + 2].uv.x, a[i + 2].uv.y);
					UIRender->PushPoint(a[i + 1].pt.x, a[i + 1].pt.y, 0, color, a[i + 1].uv.x, a[i + 1].uv.y);
				}
				UIRender->FlushPrimitive();
				++count;
				if (xr_strlen(drawn) + p.name.size() + 2 < sizeof(drawn))
				{
					xr_strcat(drawn, " ");
					xr_strcat(drawn, p.name.c_str());
				}
			}
	}
	string512 s;
	xr_sprintf(s, "%u%s", count, drawn);
	m_kt_drawn = s;
}

bool CUIMiniMap::GetPointerTo(const Fvector2& src, float item_radius, Fvector2& pos, float& heading)
{
	if (!IsRounded())
		return inherited::GetPointerTo(src, item_radius, pos, heading);

	Fvector2 clip_center = GetStaticItem()->GetHeadingPivot();
	float map_radius = WorkingArea().width() / 2.0f;
	Fvector2 direction;

	direction.sub(clip_center, src);
	heading = -direction.getH();

	float kx = UI().get_current_kx();
	float cosPT = _cos(heading);
	float sinPT = _sin(heading);
	pos.set(-map_radius * sinPT * kx, -map_radius * cosPT);
	pos.add(clip_center);

	return true;
}

bool CUIMiniMap::NeedShowPointer(Frect r)
{
	if (!IsRounded())
		return inherited::NeedShowPointer(r);

	Fvector2 clip_center = GetStaticItem()->GetHeadingPivot();

	Fvector2 spot_pos;
	r.getcenter(spot_pos);
	float dist = clip_center.distance_to(spot_pos);
	float spot_radius = r.width() / 2.0f;
	return (dist + spot_radius > WorkingArea().width() / 2.0f);
}

bool CUIMiniMap::IsRectVisible(Frect r)
{
	if (!IsRounded())
		return inherited::IsRectVisible(r);

	Fvector2 clip_center = GetStaticItem()->GetHeadingPivot();
	float vis_radius = WorkingArea().width() / 2.0f;
	Fvector2 rect_center;
	r.getcenter(rect_center);
	float spot_radius = r.width() / 2.0f;
	return clip_center.distance_to(rect_center) + spot_radius < vis_radius; //assume that all minimap spots are circular
}
