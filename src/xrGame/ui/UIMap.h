#pragma once
#include "UIStatic.h"
#include "UIWndCallback.h"

class CUIGlobalMapSpot;
class CUIMapWnd;

class CUICustomMap : public CUIStatic, public CUIWndCallback
{
protected:
	shared_str m_name;

	Frect m_BoundRect_; // real map size (meters)
	Flags16 m_flags;

	enum EFlags 
	{
		eLocked = (1 << 0),
		eRounded = (1 << 1),
		eRotate = (1 << 2)
	};

	float m_pointer_dist;
	Frect m_workingArea;
public:
	Frect& WorkingArea() { return m_workingArea; }
	Frect m_prevRect;
	shared_str m_texture;
	shared_str m_shader_name;

	CUICustomMap();
	virtual ~CUICustomMap();

	virtual void SetActivePoint(const Fvector& vNewPoint);

	void Initialize(shared_str name, LPCSTR sh_name);
	virtual Fvector2 ConvertRealToLocal(const Fvector2& src, bool for_drawing);
	// meters->pixels (relatively own left-top pos)
	Fvector2 ConvertLocalToReal(const Fvector2& src, Frect const& bound_rect);
	Fvector2 ConvertRealToLocalNoTransform(const Fvector2& src, Frect const& bound_rect);
	// meters->pixels (relatively own left-top pos)

	virtual bool GetPointerTo(const Fvector2& src, float item_radius, Fvector2& pos, float& heading);
	//position and heading for drawing pointer to src pos

	void FitToWidth(float width);
	void FitToHeight(float height);

	Fvector2 GetCurrentZoom() const
	{
		return Fvector2().set(GetWndRect().height() / BoundRect().height(), GetWndRect().width() / BoundRect().width());
	}

	const Frect& BoundRect() const { return m_BoundRect_; }
	virtual void OptimalFit(const Frect& r);

	const shared_str& MapName() { return m_name; }
	virtual CUIGlobalMapSpot* GlobalMapSpot() { return NULL; }

	virtual void Draw();
	virtual void Update();
	virtual void SendMessage(CUIWindow* pWnd, s16 msg, void* pData);
	virtual bool IsRectVisible(Frect r);
	virtual bool NeedShowPointer(Frect r);
	bool Locked() { return !!m_flags.test(eLocked); }
	void SetLocked(bool b) { m_flags.set(eLocked, b); }
	bool IsRounded() { return m_flags.test(eRounded); }
	void SetRounded(bool b) { m_flags.set(eRounded, b); }
	bool Rotate() { return m_flags.test(eRotate); }
	void SetRotate(bool b) { m_flags.set(eRotate, b); }
	void SetPointerDistance(float d) { m_pointer_dist = d; };
	float GetPointerDistance() { return m_pointer_dist; };

	virtual CUIWindow* ui_cast_window() { return this; }
	virtual CUIStatic* ui_cast_static() { return this; }
protected:
	virtual void Init_internal(const shared_str& name, CInifile& pLtx, const shared_str& sect_name, LPCSTR sh_name);

	virtual void UpdateSpots()
	{
	};
};


class CUIGlobalMap : public CUICustomMap
{
	typedef CUICustomMap inherited;

	shared_str m_prev_active_map;
	CUIMapWnd* m_mapWnd;
	float m_minZoom;
	float m_max_zoom;
public:

	virtual Fvector2 ConvertRealToLocal(const Fvector2& src, bool for_drawing);
	// pixels->pixels (relatively own left-top pos)

	CUIGlobalMap(CUIMapWnd* pMapWnd);
	virtual ~CUIGlobalMap();

	IC void SetMinZoom(float zoom) { m_minZoom = zoom; }
	IC float GetMinZoom() { return m_minZoom; }
	IC float GetMaxZoom() { return m_max_zoom; }
	IC void SetMaxZoom(float zoom) { m_max_zoom = zoom; }

	virtual bool OnMouseAction(float x, float y, EUIMessages mouse_action);

	CUIMapWnd* MapWnd() { return m_mapWnd; }
	void MoveWndDelta(const Fvector2& d);

	float CalcOpenRect(const Fvector2& center_point, Frect& map_desired_rect, float tgt_zoom);

	void ClipByVisRect();
	virtual void Update();
	virtual void Draw();
	void Initialize();

	// demonized: pointer to hovered map on PDA
	CUICustomMap* hoveredMap;
protected:
	virtual void Init_internal(const shared_str& name, CInifile& pLtx, const shared_str& sect_name, LPCSTR sh_name);
};

class CUILevelMap : public CUICustomMap
{
	typedef CUICustomMap inherited;

	CUIMapWnd* m_mapWnd;
	Frect m_GlobalRect; // virtual map size (meters)
	CUILevelMap(const CUILevelMap& obj)
	{
	}

	CUILevelMap& operator=(const CUILevelMap& obj)
	{
	}

public:
	CUILevelMap(CUIMapWnd*);
	virtual ~CUILevelMap();
	// seamless world (kt): what CUIGlobalMap::Draw has a level's map draw - all, the picture, its spots
	enum EKtPass { ktAll, ktPicture, ktSpots };
	static EKtPass kt_pass;
	const Frect& GlobalRect() const { return m_GlobalRect; }
	virtual void Draw();
	virtual void Show(bool status);
	virtual void Update();
	virtual bool OnMouseAction(float x, float y, EUIMessages mouse_action);
	virtual void SendMessage(CUIWindow* pWnd, s16 msg, void* pData);

	Frect CalcWndRectOnGlobal();
	CUIMapWnd* MapWnd() { return m_mapWnd; }

	virtual void OnFocusLost();

protected:
	virtual void UpdateSpots();
	virtual void Init_internal(const shared_str& name, CInifile& pLtx, const shared_str& sect_name, LPCSTR sh_name);
};

class CUIMiniMap : public CUICustomMap
{
	typedef CUICustomMap inherited;

public:
	CUIMiniMap();
	virtual ~CUIMiniMap();
	virtual void Draw();
	virtual bool GetPointerTo(const Fvector2& src, float item_radius, Fvector2& pos, float& heading);
	//position and heading for drawing pointer to src pos
	virtual bool NeedShowPointer(Frect r);
	virtual bool IsRectVisible(Frect r);

	// seamless world (kt, #583): the circle shows every picture of the world it meets, not only the one of the
	// actor's location - the levels' own (their level.ltx [level_map], moved by kt_level_offset) and ours
	// ([kt_minimap_pictures] of game.ltx), in one fixed world order. Off without the world and under the ground.
	void kt_world(const Fvector& actor_world, bool on);
	shared_str kt_pictures_probe() const; // "count name ..." of the pictures the circle showed, empty when off
protected:
	virtual void UpdateSpots();
	virtual void Init_internal(const shared_str& name, CInifile& pLtx, const shared_str& sect_name, LPCSTR sh_name);

	struct KtPicture
	{
		shared_str name;
		shared_str texture;
		Frect world; // x1 z1 x2 z2 of the world it covers, z up (the picture's top is the north)
		ui_shader shader;
		bool loaded;
	};
	xr_vector<KtPicture> m_kt_pictures;
	bool m_kt_read = false;
	bool m_kt_on = false;
	Fvector2 m_kt_actor; // x z of the world, set with m_kt_on (kt_world)
	shared_str m_kt_drawn; // "count name name ..." of the last frame, for level.kt_minimap_pictures()
	void kt_read_pictures();
	void kt_draw_pictures(float pt_radius, const Fvector2& center, float angle, float kx, const Fvector2& scale);
};
