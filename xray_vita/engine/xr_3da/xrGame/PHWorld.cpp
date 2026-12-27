#include "StdAfx.h"

#include "PHWorld.h"
#include "tri-colliderknoopc/dTriList.h"
#include "PhysicsCommon.h"
#include "Level.h"
#include "ExtendedGeom.h"
#include "dRayMotions.h"
#include "PHCollideValidator.h"
#include "GameMtlLib.h"
#ifdef    DEBUG
#	include "PHDebug.h"
#endif
#include "PHCommander.h"
#include "PHSimpleCalls.h"
#include "PHSynchronize.h"
#include "PHNetState.h"
#ifdef XR_PORT
// "profile" in now.txt: where the time of the physics goes and which objects take it
#include "PHShell.h"
#include "PHElement.h"
#include "PHCharacter.h"
#include "PhysicsShellHolder.h"
extern ENGINE_API bool	xr_profile;
struct xr_ph_cost		{ CPHObject* o; string64 name; u64 collide, island; u32 steps, joints, bodies; };
static xr_ph_cost		xr_ph[64];
u64       				xr_ph_phase[5];		// collide, tune, islands, data, whole
u64       				xr_ph_ahead;			// contacts with the level for all objects at once
static u32				xr_ph_steps, xr_ph_frames, xr_ph_most, xr_ph_awake;
static xr_ph_cost*		xr_ph_whose			(CPHObject* o)
{
	for (u32 i=0; i<64; i++)	{
		xr_ph_cost&		c	= xr_ph[i];
		if (c.o==o)		return &c;
		if (c.o)		continue;
		c.o				= o;
		CPhysicsShellHolder*	h	= 0;
		const char*		kind	= "other";
		if (o->CastType()==CPHObject::tpCharacter)	{ h = static_cast<CPHCharacter*>(o)->PhysicsRefObject(); kind = "walks"; }
		else if (CPHShell* s = dynamic_cast<CPHShell*>(o))	{ kind = "shell"; if (s->get_ElementsNumber()) h = s->get_ElementByStoreOrder(0)->PhysicsRefObject(); }
		sprintf_s		(c.name,"%s %.50s",kind,h?*h->cName():"?");
		return			&c;
	}
	return 0;
}
static void				xr_ph_show			()
{
	static u32			shown	= 0;
	if (Device.dwTimeGlobal<shown+5000)	return;
	shown				= Device.dwTimeGlobal;
	if (xr_ph_frames && xr_ph_steps)	{
		const float		ms	= 1000.f/float(CPU::qpc_freq)/float(xr_ph_frames);
		Msg	("* [time] physics: %.1f ms a frame: collide %.1f, tune %.1f, solve %.1f, move %.1f; %.1f steps a frame, at most %d; %.1f objects awake",
			float(xr_ph_phase[4])*ms,float(xr_ph_phase[0])*ms,float(xr_ph_phase[1])*ms,float(xr_ph_phase[2])*ms,float(xr_ph_phase[3])*ms,
			float(xr_ph_steps)/float(xr_ph_frames),xr_ph_most,float(xr_ph_awake)/float(xr_ph_steps));
		extern u64	xr_ph_find[2];	extern u32	xr_ph_asked[2], xr_ph_contacts[2];
		for (int i=0; i<2; i++)	{ Msg("* [time]   contacts %s: %.2f ms a step, %.1f asked, %.1f found",i?"with the level":"between objects",float(xr_ph_find[i])*CPU::clk_to_milisec/_max(xr_ph_steps,1u),float(xr_ph_asked[i])/_max(xr_ph_steps,1u),float(xr_ph_contacts[i])/_max(xr_ph_steps,1u)); xr_ph_find[i] = 0; xr_ph_asked[i] = xr_ph_contacts[i] = 0; }
		extern u32	xr_ph_checked[5];
		Msg("* [time]   contacts with the level ahead: %.2f ms a step, found anew %u; checked %u, different %u; objects checked %u, different %u",float(xr_ph_ahead)*CPU::clk_to_milisec/_max(xr_ph_steps,1u),xr_ph_checked[2],xr_ph_checked[0],xr_ph_checked[1],xr_ph_checked[3],xr_ph_checked[4]);
		extern u64	xr_ph_pair[2];
		if (xr_ph_checked[3])	Msg("* [time]   between objects: old way %.3f ms a step, new %.3f",float(xr_ph_pair[0])*CPU::clk_to_milisec/_max(xr_ph_steps,1u),float(xr_ph_pair[1])*CPU::clk_to_milisec/_max(xr_ph_steps,1u));
		xr_ph_pair[0] = xr_ph_pair[1] = 0;
		xr_ph_ahead = 0; xr_ph_checked[0] = xr_ph_checked[2] = xr_ph_checked[3] = 0;
		{ extern u32 xr_aim_n[7]; extern u64 xr_aim_t[4]; const float f = 1000.f/float(CPU::qpc_freq);
		Msg("* [time] in the line of fire: %u checks, %.2f ms (rays %.2f, who is near %.2f): %u rays, %u for people, %u to see how far; %u asked again in the frame; %u full checks, %.2f ms",xr_aim_n[0],float(xr_aim_t[0])*f,float(xr_aim_t[1])*f,float(xr_aim_t[2])*f,xr_aim_n[1],xr_aim_n[2],xr_aim_n[3],xr_aim_n[4],xr_aim_n[5],float(xr_aim_t[3])*f);
		ZeroMemory(xr_aim_n,sizeof xr_aim_n); ZeroMemory(xr_aim_t,sizeof xr_aim_t); }
		{ extern u32 xr_plan_count[2][5]; extern u64 xr_plan_ticks[2];
		for (int k=0; k<2; k++)	{ u32* c = xr_plan_count[k];
			Msg("* [time] plans, %s: %u found before, %u searched in %.2f ms each; %u checked, %u different; %u known to fail",k?"weapons":"decisions",c[0],c[1],float(xr_plan_ticks[k])*1000.f/float(CPU::qpc_freq)/float(_max(1u,c[1])),c[2],c[3],c[4]); }
		ZeroMemory(xr_plan_count,sizeof xr_plan_count); ZeroMemory(xr_plan_ticks,sizeof xr_plan_ticks); }
		extern unsigned	xr_pool_stat[2];	extern int	xr_pool_helpers;
		Msg	("* [time]   solved in parts: %u by its own thread, %u by %d helpers",xr_pool_stat[0],xr_pool_stat[1],xr_pool_helpers); xr_pool_stat[0] = xr_pool_stat[1] = 0;
		extern u64	xr_ph_solver[2];	extern u32	xr_ph_solved[2];
		Msg	("* [time]   bodies of the dead: exact solver %d times, %.3f ms each; quick solver %d times, %.3f ms each",
			xr_ph_solved[0],1000.f*float(xr_ph_solver[0])/float(CPU::qpc_freq)/float(_max(1u,xr_ph_solved[0])),xr_ph_solved[1],1000.f*float(xr_ph_solver[1])/float(CPU::qpc_freq)/float(_max(1u,xr_ph_solved[1])));
		extern unsigned	xr_lcp[4], xr_lcp_block_failed;
		if (xr_ph_solved[0])	{ const float n = 1.f/float(xr_ph_solved[0]);
			Msg	("* [time]   exact solver: %.0f rows (%.0f without limits), %.1f solves, %.1f removals each, old method had to help %u times",xr_lcp[0]*n,xr_lcp[3]*n,xr_lcp[1]*n,xr_lcp[2]*n,xr_lcp_block_failed); xr_lcp_block_failed = 0; }
		ZeroMemory		(xr_lcp,sizeof(xr_lcp));
		xr_ph_solver[0] = xr_ph_solver[1] = 0; xr_ph_solved[0] = xr_ph_solved[1] = 0;
		for (u32 k=0; k<6; k++)	{
			u32			b	= 0;
			for (u32 i=1; i<64; i++)	if (xr_ph[i].collide+xr_ph[i].island>xr_ph[b].collide+xr_ph[b].island)	b = i;
			xr_ph_cost&	c	= xr_ph[b];
			if (!(c.collide+c.island))	break;
			Msg	("* [time]   %s: collide %.2f ms, solve %.2f ms a frame, awake %d of %d steps, at most %d joints, %d bodies",c.name,float(c.collide)*ms,float(c.island)*ms,c.steps,xr_ph_steps,c.joints,c.bodies);
			c.collide = c.island = 0;
		}
	}
	ZeroMemory			(xr_ph,sizeof(xr_ph)); ZeroMemory(xr_ph_phase,sizeof(xr_ph_phase));
	xr_ph_steps = xr_ph_frames = xr_ph_most = xr_ph_awake = 0;
}
#endif
//////////////////////////////////////////////////////////////
//////////////CPHMesh///////////////////////////////////////////
///////////////////////////////////////////////////////////
BOOL g_bDebugDumpPhysicsStep				=					0;

void CPHMesh ::Create(dSpaceID space, dWorldID world){
	Geom = dCreateTriList(space, 0, 0);
	
}
/////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////////

void CPHMesh ::Destroy(){
	
	dGeomDestroy(Geom);
	dTriListClass=-1;

}



////////////////////////////////////////////////////////////////////////////
///////////CPHWorld/////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////
//#define PH_PLAIN
#ifdef PH_PLAIN
dGeomID plane;
#endif

#ifdef DEBUG 

void CPHWorld::OnRender()
{

	PH_DBG_Render();
}
#endif
CPHWorld::CPHWorld()
{
	disable_count=0;
	m_frame_time=0.f;
	m_previous_frame_time=0.f;
	b_frame_mark=false;
	m_steps_num=0;
	m_frame_sum=0.f;
	m_delay=0; 
	m_previous_delay=0;
	m_reduce_delay=0;
	m_update_delay_count=0;
	b_world_freezed=false;
	b_processing=false;
	m_gravity	=default_world_gravity;
	b_exist=false;
}
void CPHWorld::SetStep(dReal s)
{
	fixed_step											=	s;
	world_cfm											=	CFM(SPRING_S(base_cfm,base_erp,base_fixed_step),DAMPING(base_cfm,base_erp));
	world_erp											=	ERP(SPRING_S(base_cfm,base_erp,base_fixed_step),DAMPING(base_cfm,base_erp));
	world_spring										=	1.0f*SPRING	(world_cfm,world_erp);
	world_damping										=	1.0f*DAMPING(world_cfm,world_erp);
	if(ph_world&&ph_world->Exist())
	{
		float	frame_time					=	Device.fTimeDelta;
		u32		it_number					=	iFloor	(frame_time /fixed_step);
		frame_time							-=	it_number*fixed_step;
		ph_world->m_previous_frame_time		=	frame_time;
		ph_world->m_frame_time				=	frame_time;
	}
}
void CPHWorld::Create()
{
	dWorldID phWorld=0;
	
	if (psDeviceFlags.test(mtPhysics))	Device.seqFrameMT.Add	(this,REG_PRIORITY_HIGH);
	else								Device.seqFrame.Add		(this,REG_PRIORITY_LOW);
	
	m_commander							=xr_new<CPHCommander>();
	//dVector3 extensions={2048,256,2048};
	/*
	Fbox	level_box		=	Level().ObjectSpace.GetBoundingVolume();
	Fvector level_size,level_center;
	level_box				.	getsize		(level_size);
	level_box				.	getcenter	(level_center);
	dVector3 extensions		=	{ level_size.x ,256.f,level_size.z};
	dVector3 center			=	{level_center.x,0.f,level_center.z};
	*/

#ifdef ODE_SLOW_SOLVER
#else

	dWorldSetAutoEnableDepthSF1(phWorld, 100000000);
	///dWorldSetContactSurfaceLayer(phWorld,0.f);
	//phWorld->contactp.min_depth =0.f;

#endif
	ContactGroup			= dJointGroupCreate(0);		
	dWorldSetGravity		(phWorld, 0,-Gravity(), 0);//-2.f*9.81f
	Mesh.Create				(0,phWorld);
#ifdef PH_PLAIN
	plane=dCreatePlane(Space,0,1,0,0.3f);
#endif

	//const  dReal k_p=2400000.f;//550000.f;///1000000.f;
	//const dReal k_d=200000.f;
	dWorldSetERP(phWorld, ERP(world_spring,world_damping) );
	dWorldSetCFM(phWorld, CFM(world_spring,world_damping));
	//dWorldSetERP(phWorld,  0.2f);
	//dWorldSetCFM(phWorld,  0.000001f);
	disable_count=0;
	m_motion_ray=dCreateRayMotions(0);
	phBoundaries.set(Level().ObjectSpace.GetBoundingVolume());
	phBoundaries.y1-=30.f;
	CPHCollideValidator::Init();
	b_exist=true;
}

/////////////////////////////////////////////////////////////////////////////

void CPHWorld::Destroy()
{
	r_spatial.clear();
	xr_delete(m_commander);
#ifdef XR_PORT
	extern void	xr_level_destroy();
	xr_level_destroy	();
#endif
	Mesh.Destroy();
#ifdef PH_PLAIN
	dGeomDestroy(plane);
#endif
#ifdef DEBUG
	PH_DBG_Clear();
#endif
	dGeomDestroy(m_motion_ray);
	dJointGroupEmpty(ContactGroup);
	dJointGroupDestroy(ContactGroup);
	ContactFeedBacks.clear();
	ContactEffectors.clear();
	dCloseODE();
	dCylinderClassUser=-1;
	dRayMotionsClassUser=-1;
	Device.seqFrameMT.Remove	(this);
	Device.seqFrame.Remove		(this);
	b_exist=false;
}
void CPHWorld::SetGravity(float g)
{
	m_gravity				=g;
	dWorldID phWorld		=0;
	dWorldSetGravity		(phWorld, 0,-m_gravity, 0);//-2.f*9.81f

}

void CPHWorld::OnFrame()
{
	// Msg									("------------- physics: %d / %d",u32(Device.dwFrame),u32(m_steps_num));
	//просчитать полет пуль
	/*
	Device.Statistic->TEST0.Begin		();
	Level().BulletManager().Update		();
	Device.Statistic->TEST0.End			();
	*/
#ifdef DEBUG 
	DBG_DrawFrameStart();
	DBG_DrawStatBeforeFrameStep();
#endif
	Device.Statistic->Physics.Begin		();
#ifdef XR_PORT
	const u64	xr_began				= CPU::QPC();
#endif
	FrameStep							(Device.fTimeDelta);
#ifdef XR_PORT
	if (xr_profile)	{ xr_ph_phase[4] += CPU::QPC()-xr_began; xr_ph_frames++; xr_ph_show(); }
#endif
	Device.Statistic->Physics.End		();
#ifdef DEBUG
	DBG_DrawStatAfterFrameStep();

#endif
}

//////////////////////////////////////////////////////////////////////////////
//static dReal frame_time=0.f;
static u32 start_time=0;
#ifdef XR_PORT
// Bodies that touch, or are joined, form a group. Groups have nothing in common, so several cores solve them at once.
#include "xr_pool.h"
#include "../../xrCore/xr_slow.h"
struct xr_group			{ CPHObject* o; xr_ph_cost* log; int cost; };
static void				xr_solve_group		(void* groups, int i)
{
	const xr_group&		g		= ((xr_group*)groups)[i];
	const u64			q		= CPU::QPC();
	const u32			nj		= g.o->Island().nj, nb = g.o->Island().nb;
	g.o->IslandStep		(fixed_step);
	if (xr_ph_cost* c = g.log)	{ c->island += CPU::QPC()-q; c->joints = _max(c->joints,nj); c->bodies = _max(c->bodies,nb); }
}
static bool				xr_group_larger		(const xr_group& a, const xr_group& b)	{ return a.cost>b.cost; }
static void				xr_solve			(PH_OBJECT_STORAGE& objects)
{
	static xr_vector<xr_group>	groups;
	groups.clear		();
	int					work	= 0;
	for (PH_OBJECT_I i=objects.begin(); objects.end()!=i; ++i)	{
		CPHIsland&		l		= (*i)->Island();
		if (!l.IsActive() || l.nb<=0)	continue;
		xr_group		g		= { *i, xr_profile?xr_ph_whose(*i):0, l.nb+(l.xr_exact()?3:1)*l.nj };
		// a pile: its solver shares the work out itself
		if (l.nb>30)	{ xr_solve_group(&g,0); continue; }
		work			+= g.cost;
		groups.push_back(g);
	}
	if (groups.empty())	return;
	std::stable_sort	(groups.begin(),groups.end(),xr_group_larger);
	// a few small things are done sooner than a helper is awake
	if (work-groups[0].cost>=20)	xr_pool_run	(&xr_solve_group,&groups[0],int(groups.size()));
	else	for (u32 i=0; i<groups.size(); ++i)	xr_solve_group(&groups[0],i);
}
#endif
void CPHWorld::Step()
{
#ifdef DEBUG
	dbg_reused_queries_per_step	=0			;
	dbg_new_queries_per_step	=0			;
#endif
	
	VERIFY(b_processing||IsFreezed());

	PH_OBJECT_I			i_object;
	PH_UPDATE_OBJECT_I	i_update_object;

	if(disable_count==0)
	{
		disable_count=worldDisablingParams.objects_params.L2frames;
		for(i_object=m_recently_disabled_objects.begin();m_recently_disabled_objects.end() != i_object;)
		{
			CPHObject* obj=(*i_object);
			obj->check_recently_deactivated();
			++i_object;
		}
	}
	--disable_count;

	++m_steps_num;
	Device.Statistic->ph_collision.Begin	();

#ifdef XR_PORT
	u64	xr_t		= CPU::QPC();
#	define XR_PHASE(n)	if (xr_profile) { const u64 q = CPU::QPC(); xr_ph_phase[n] += q-xr_t; xr_t = q; }
	if (xr_profile)	xr_ph_steps++;
#else
#	define XR_PHASE(n)
#endif
#ifdef XR_PORT
	extern void	xr_level_ahead(PH_OBJECT_STORAGE&), xr_level_end();
	xr_level_ahead	(m_objects);
	if (xr_profile)	xr_ph_ahead += CPU::QPC()-xr_t;
#endif
	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
#ifdef XR_PORT
		if (xr_profile)	{
			const u64	q	= CPU::QPC();
			obj->Collide	();
			xr_ph_awake++;
			if (xr_ph_cost* c = xr_ph_whose(obj))	{ c->collide += CPU::QPC()-q; c->steps++; }
		} else
#endif
		obj->Collide();

		++i_object;
	}
#ifdef XR_PORT
	xr_level_end	();
	if (xr_slow)	xr_slow_note("physics step:","collide",CPU::QPC()-xr_t);
	const u64	xr_solving	= xr_slow?CPU::QPC():0;
#endif
	Device.Statistic->ph_collision.End	();
	XR_PHASE(0)

#ifdef DEBUG
	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		DBG_DrawPHObject(obj);
		++i_object;
	}
#endif

	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{	
		CPHObject* obj=(*i_object);
		++i_object;
		obj->PhTune(fixed_step);
	}

	for(i_update_object=m_update_objects.begin();m_update_objects.end() != i_update_object;)
	{	CPHUpdateObject* obj=(*i_update_object);
		++i_update_object;
		obj->PhTune(fixed_step);
	}

	XR_PHASE(1)
	Device.Statistic->ph_core.Begin		();
#ifdef DEBUG
	dbg_bodies_num=0;
	dbg_joints_num=0;
	dbg_islands_num=0;
#endif
//////////////////////////////////////////////////////////////////////
	m_commander						->update();
//////////////////////////////////////////////////////////////////////
#ifdef XR_PORT
	xr_solve			(m_objects);
#else
	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{	
		CPHObject* obj=(*i_object);
		++i_object;
#ifdef DEBUG
		if(ph_dbg_draw_mask.test(phDbgDrawObjectStatistics))
		{
			if(obj->Island().IsActive())
			{
				dbg_islands_num++;
				dbg_joints_num+=obj->Island().nj;
				dbg_bodies_num+=obj->Island().nb;
			}
		}
#endif

		obj->IslandStep(fixed_step);
	}

#endif

	Device.Statistic->ph_core.End		();
#ifdef XR_PORT
	if (xr_solving)	xr_slow_note("physics step:","tune and solve",CPU::QPC()-xr_solving);
#endif
	XR_PHASE(2)


	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		++i_object;
		obj->IslandReinit();
		obj->PhDataUpdate(fixed_step);
		obj->spatial_move();
	}

	for(i_update_object=m_update_objects.begin();m_update_objects.end() != i_update_object;)
	{	CPHUpdateObject* obj=*i_update_object;
	++i_update_object;
	obj->PhDataUpdate(fixed_step);
	}
#ifdef DEBUG
	dbg_contacts_num=ContactGroup->num;
#endif
	XR_PHASE(3)
	dJointGroupEmpty(ContactGroup);//this is to be called after PhDataUpdate!!!-the order is critical!!!
	ContactFeedBacks.empty();
	ContactEffectors.empty();



	if(physics_step_time_callback) 
	{
		physics_step_time_callback(start_time,start_time+u32(fixed_step*1000));	
		start_time += u32(fixed_step*1000);
	};


}

void CPHWorld::StepTouch()
{
	PH_OBJECT_I			i_object;
	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		obj->Collide();

		++i_object;
	}

	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		++i_object;
		obj->Island().Enable();
	}
	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		++i_object;
		obj->IslandReinit();
		obj->spatial_move();
	}
	dJointGroupEmpty(ContactGroup);
	ContactFeedBacks.empty();
	ContactEffectors.empty();
}

u32 CPHWorld::CalcNumSteps (u32 dTime)
{
	if (dTime < m_frame_time*1000) return 0;
	u32 res = iCeil((float(dTime) - m_frame_time*1000) / (fixed_step*1000));
//	if (dTime < fixed_step*1000) return 0;
//	u32 res = iFloor((float(dTime) / 1000 / fixed_step)+0.5f);
	return res;
};

void CPHWorld::FrameStep(dReal step)
{
	if(IsFreezed())		return;
	
	VERIFY		(_valid(step))	;
	step	*=	phTimefactor	;
	// compute contact joints and forces

	//step+=astep;

	//const  dReal k_p=24000000.f;//550000.f;///1000000.f;
	//const dReal k_d=400000.f;
	u32 it_number;
	float frame_time=m_frame_time;
	frame_time+=step;
	//m_frame_sum+=step;
#ifdef DEBUG
	if(ph_dbg_draw_mask.test(phDbgDrawObjectStatistics))
	{
		static float dbg_iterations=0.f;
		dbg_iterations=dbg_iterations*0.9f+step/fixed_step*0.1f;
		b_processing=true;
		DBG_OutText("phys steps per frame %2.1f",dbg_iterations);
		b_processing=false;
	}
#endif
	if(!(frame_time<fixed_step))
	{
		it_number				=	iFloor	(frame_time/fixed_step);
		frame_time				-=	it_number*fixed_step;
		m_previous_frame_time	=	m_frame_time;
		m_frame_time			=	frame_time;
		b_frame_mark			=	!b_frame_mark;
	}
	else
	{
		m_frame_time=	frame_time;
		return		;
	}
	//for(UINT i=0;i<(m_reduce_delay+1);++i)
	b_processing=true;

	start_time = Device.dwTimeGlobal;// - u32(m_frame_time*1000);
	if(g_bDebugDumpPhysicsStep&&it_number>20)Msg("!!!TOO MANY PHYSICS STEPS PER FRAME = %d !!!",it_number);
#ifdef XR_PORT
	if (xr_profile && it_number>xr_ph_most)	xr_ph_most = it_number;
#endif
	for(UINT i=0; i<it_number;++i)	Step();
	b_processing=false;
}

void CPHWorld::AddObject(CPHObject* object){
	m_objects.push_back(object);
	//xr_list <CPHObject*> ::iterator i= m_objects.end();
	//return (--m_objects.end());
};
void CPHWorld::AddRecentlyDisabled(CPHObject* object)
{
	m_recently_disabled_objects.push_back(object);
}
void CPHWorld::RemoveFromRecentlyDisabled(PH_OBJECT_I i)
{
	m_recently_disabled_objects.erase(i);
}

void CPHWorld::AddUpdateObject(CPHUpdateObject* object)
{
//.	if(object->IsFreezed())m_freezed_update_objects.erase(i);
	m_update_objects.push_back(object);
}

void CPHWorld::RemoveUpdateObject(PH_UPDATE_OBJECT_I i)
{
	m_update_objects.erase(i);
}

void CPHWorld::RemoveObject(PH_OBJECT_I i){
	m_objects.erase((i));
};

void CPHWorld::AddFreezedObject(CPHObject* obj)
{
	m_freezed_objects.push_back(obj);
}

void CPHWorld::RemoveFreezedObject(PH_OBJECT_I i)
{
	m_freezed_objects.erase(i);
}
void CPHWorld::Freeze()
{
	R_ASSERT2(!b_world_freezed,"already freezed!!!");
	m_freezed_objects.move_items(m_objects);
	PH_OBJECT_I iter=m_freezed_objects.begin(),
		e=	m_freezed_objects.end()	;
	
	for(; e != iter;++iter)
		(*iter)->FreezeContent();
	m_freezed_update_objects.move_items(m_update_objects);
	b_world_freezed=true;
}
void CPHWorld::UnFreeze()
{
	R_ASSERT2(b_world_freezed,"is not freezed!!!");
	PH_OBJECT_I iter=m_freezed_objects.begin(),
		e=	m_freezed_objects.end()	;
	for(; e != iter;++iter)
		(*iter)->UnFreezeContent();
	m_objects.move_items(m_freezed_objects);
	m_update_objects.move_items(m_freezed_update_objects);
	b_world_freezed=false;
}
bool CPHWorld::IsFreezed()
{
	return b_world_freezed;
}

void CPHWorld::CutVelocity(float l_limit,float a_limit)
{
	PH_OBJECT_I			i_object;
	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		obj->CutVelocity(l_limit,a_limit);
		++i_object;
	}
}
void CPHWorld::NetRelcase(CPhysicsShell *s)
{
	CPHReqComparerHasShell c(s);
	m_commander->remove_calls(&c);
}
void CPHWorld::AddCall(CPHCondition*c,CPHAction*a)
{
	m_commander->add_call(c,a);
}
u16 CPHWorld::ObjectsNumber()
{
	return m_objects.count();
}
u16 CPHWorld::UpdateObjectsNumber()
{
	return m_update_objects.count();
}
void CPHWorld::GetState(V_PH_WORLD_STATE& state)
{
	state.clear();
	PH_OBJECT_I			i_object;
	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		const u16 els=obj->get_elements_number();
		for(u16 i=0;els>i;++i)
		{
			std::pair<CPHSynchronize*,SPHNetState> s;
			s.first=obj->get_element_sync(i);
			s.first->get_State(s.second);
			state.push_back(s);
		}
		++i_object;
	}	
}