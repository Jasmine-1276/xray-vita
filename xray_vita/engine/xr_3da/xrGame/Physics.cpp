#include "StdAfx.h"
#include "PHDynamicData.h"
#include "Physics.h"
#include "tri-colliderknoopc/dTriList.h"
#include "PHContactBodyEffector.h"
#include "GameMtlLib.h"
#include "GameObject.h"
#include "PhysicsShellHolder.h"
#include "PHCollideValidator.h"
#ifdef DEBUG
#include "PHDebug.h"
#endif
///////////////////////////////////////////////////////////////
#pragma warning(disable:4995)
#pragma warning(disable:4267)
#include "../../xrODE/ode/src/collision_kernel.h"
#include "../../xrODE/ode/src/joint.h"
#include "../../xrODE/ode/src/objects.h"
#pragma warning(default:4267)
#pragma warning(default:4995)

extern CPHWorld *ph_world;
///////////////////////////////////////////////////////////////////

#include "ExtendedGeom.h"
//union dInfBytes dInfinityValue = {{0,0,0x80,0x7f}};
PhysicsStepTimeCallback		*physics_step_time_callback				= 0;

const dReal 		default_w_limit									= 9.8174770f;//(M_PI/16.f/(fixed_step=0.02f));
const dReal 		default_l_limit									= 150.f;//(3.f/fixed_step=0.02f);
const dReal 		default_l_scale									= 1.01f;
const dReal 		default_w_scale									= 1.01f;
const dReal			default_k_l										= 0.0002f;//square resistance !!
const dReal			default_k_w										= 0.05f;

const dReal			mass_limit										= 10000.f;//some conventional value used as evaluative param (there is no code restriction on mass)
extern const u16	max_joint_allowed_for_exeact_integration		= 30;

//base	params
const dReal base_fixed_step											=	0.02f				;
const dReal base_erp												=	0.54545456f			;
const dReal base_cfm												=	1.1363636e-006f		;
//base params
#ifdef XR_PORT
dReal 			fixed_step											=	0.02f;	// 50 steps a second, half the work; "ph_frequency 100" for the PC's
#else
dReal 			fixed_step											=	0.01f;
#endif
dReal 			world_cfm											=	CFM(SPRING_S(base_cfm,base_erp,base_fixed_step),DAMPING(base_cfm,base_erp));
dReal 			world_erp											=	ERP(SPRING_S(base_cfm,base_erp,base_fixed_step),DAMPING(base_cfm,base_erp));
dReal			world_spring										=	1.0f*SPRING	(world_cfm,world_erp);
dReal			world_damping										=	1.0f*DAMPING(world_cfm,world_erp);


const dReal			default_world_gravity							=	2*9.81f;


/////////////////////////////////////////////////////

int			phIterations											= 18;
float		phTimefactor											= 1.f;
float		phBreakCommonFactor										= 0.01f;
float		phRigidBreakWeaponFactor								= 1.f;
Fbox		phBoundaries											= {1000.f,1000.f,-1000.f,-1000.f};
float		ph_tri_query_ex_aabb_rate								= 1.3f;
int			ph_tri_clear_disable_count								= 10;
dWorldID	phWorld;

/////////////////////////////////////
dJointGroupID	ContactGroup;
CBlockAllocator	<dJointFeedback,128>		ContactFeedBacks;
CBlockAllocator	<CPHContactBodyEffector,128> ContactEffectors;

///////////////////////////////////////////////////////////
class SApplyBodyEffectorPred
{

public:
	SApplyBodyEffectorPred()
	{
	}

	void	operator	()(CPHContactBodyEffector* pointer) const
	{
		pointer->Apply();
	}
};
/////////////////////////////////////////////////////////////////////////////
IC void add_contact_body_effector(dBodyID body,const dContact& c,SGameMtl* material)
{
	CPHContactBodyEffector* effector=(CPHContactBodyEffector*)dBodyGetData(body);
	if(effector)
		effector->Merge(c,material);
	else
	{	
		effector=ContactEffectors.add();
		effector->Init(body,c,material);
		dBodySetData(body,(void*)effector);
	}
}








#ifdef XR_PORT
extern ENGINE_API bool	xr_profile;
u64						xr_ph_find[2];							// "profile": time in dCollide; 0 between objects, 1 with the level
u32						xr_ph_asked[2], xr_ph_contacts[2];

// The contacts with the level take longest, and those of one object do not depend on the others. So several cores find them
// for all awake objects ahead, and each object's are used when it is its turn, as before. What the search reads and changes
// is kept as it was until then; if it has changed in between, the contacts are found anew. The result is the same.
#include "xr_pool.h"
#include "tri-colliderknoopc/xr_effect.h"
struct xr_touch			{ dReal pos[3], R[12], vel[3], last[3]; CDB::TRI *neg, *b_neg; int flags; };
struct xr_level_slot	{ CPHObject* o; dGeomID space; xr_vector<dGeomID> parts; xr_vector<xr_touch> before, after; xr_vector<dContact> found; xr_vector<xr_effect_call> effects; bool ready; };
static const int		xr_most			= 810;
static xr_vector<xr_level_slot*>	xr_slots;			// kept, for their memory
static u32				xr_slots_used;
static dGeomID			xr_mesh[3];						// each thread has its own collider of the level
static int				xr_mesh_taken[3];
static dContact			xr_room[3][xr_most];
int						xr_ph_check		= 0;			// "ph_check 1": find all contacts in the old way as well and compare
u64						xr_ph_pair[2];					// when comparing: time between objects, old way and new
u32						xr_ph_checked[5];				// with the level: compared, different, found anew; objects: compared, different
extern "C" int			xr_space_plain;					// ODE: compare all parts of two objects

static void				xr_parts		(dGeomID g, xr_vector<dGeomID>& to)		// a part of several shapes is a space in the space
{
	if (!dGeomIsSpace(g))	{ to.push_back(g); return; }
	for (int i=0, n=dSpaceGetNumGeoms((dSpaceID)g); i<n; i++)	xr_parts(dSpaceGetGeom((dSpaceID)g,i),to);
}
static void				xr_look			(dGeomID g, xr_touch& t)
{
	ZeroMemory			(&t,sizeof(t));
	CopyMemory			(t.pos,dGeomGetPosition(g),sizeof(t.pos));
	CopyMemory			(t.R,dGeomGetRotation(g),sizeof(t.R));
	if (dBodyID b = dGeomGetBody(g))	CopyMemory(t.vel,dBodyGetLinearVel(b),sizeof(t.vel));
	const dxGeomUserData&	d	= *retrieveGeomUserData(g);
	CopyMemory			(t.last,d.last_pos,sizeof(t.last));
	t.neg				= d.neg_tri; t.b_neg = d.b_neg_tri;
	t.flags				= int(d.pushing_neg)|int(d.pushing_b_neg)<<1|int(d.b_static_colide)<<2|int(!!dGeomIsEnabled(g))<<3;
}
static void				xr_put			(dGeomID g, const xr_touch& t)
{
	dxGeomUserData&		d	= *retrieveGeomUserData(g);
	CopyMemory			(d.last_pos,t.last,sizeof(t.last));
	d.neg_tri			= t.neg; d.b_neg_tri = t.b_neg;
	d.pushing_neg		= !!(t.flags&1); d.pushing_b_neg = !!(t.flags&2);
}
// Contacts of a space with the level, by the collider of mesh k; sounds and marks are only noted
static int				xr_level_ask	(int k, dGeomID space, dContact* c, xr_vector<xr_effect_call>& effects)
{
	const dGeomID		level	= ph_world->GetMeshGeom();
	effects.clear		();
	xr_level_note		(xr_mesh[k],&effects);
	const int			n		= dCollide(xr_mesh[k],space,xr_most,&c[0].geom,sizeof(dContact));
	xr_level_note		(xr_mesh[k],0);
	for (int i=0; i<n; i++)	if (c[i].geom.g1==xr_mesh[k])	c[i].geom.g1 = level;
	for (u32 i=0; i<effects.size(); i++)	{ dContactGeom& g = effects[i].c; if (g.g1==xr_mesh[k]) g.g1 = level; if (g.g2==xr_mesh[k]) g.g2 = level; }
	return				n;
}
static bool				xr_same			(const dContactGeom& a, const dContactGeom& b)
{
	return				!memcmp(a.pos,b.pos,12) && !memcmp(a.normal,b.normal,12) && !memcmp(&a.depth,&b.depth,4) && a.g1==b.g1 && a.g2==b.g2;
}
static void				xr_level_find	(void*, int i)
{
	xr_level_slot&		s	= *xr_slots[i];
	int					k	= 0;
	while (__atomic_exchange_n(&xr_mesh_taken[k],1,__ATOMIC_ACQUIRE))	k = (k+1)%3;
	const int			parts	= int(s.parts.size());
	s.before.resize		(parts); s.after.resize(parts);
	for (int p=0; p<parts; p++)	xr_look(s.parts[p],s.before[p]);
	const int			n	= xr_level_ask(k,s.space,xr_room[k],s.effects);
	for (int p=0; p<parts; p++)	{ const dGeomID g = s.parts[p]; xr_look(g,s.after[p]); xr_put(g,s.before[p]); }
	s.found.assign		(xr_room[k],xr_room[k]+n);
	s.ready				= true;
	__atomic_store_n	(&xr_mesh_taken[k],0,__ATOMIC_RELEASE);
}
void					xr_level_ahead	(PH_OBJECT_STORAGE& objects)
{
	if (xr_pool_helpers<=0)	return;
	if (!xr_mesh[0])	for (int k=0; k<3; k++)	xr_mesh[k] = dCreateTriList(0,0,0);
	int					all	= 0;
	for (PH_OBJECT_I i=objects.begin(); objects.end()!=i; ++i)	{
		CPHObject*		o	= *i;
		const dGeomID	g	= o->xr_level_space();
		if (!g)			continue;
		if (xr_slots_used==xr_slots.size())	xr_slots.push_back(xr_new<xr_level_slot>());
		xr_level_slot&	s	= *xr_slots[xr_slots_used];
		s.parts.clear	();
		xr_parts		(g,s.parts);
		bool			can		= !s.parts.empty();
		for (u32 p=0; p<s.parts.size() && can; p++)	can = !!retrieveGeomUserData(s.parts[p]);
		if (!can)		continue;
		s.o				= o; s.space = g; s.ready = false;
		o->xr_level		= int(xr_slots_used++);
		all				+= int(s.parts.size());
	}
	if (xr_slots_used>1 && all>=8)	xr_pool_run(&xr_level_find,0,int(xr_slots_used));
}
void					xr_level_end	()
{
	for (u32 i=0; i<xr_slots_used; i++)	xr_slots[i]->o->xr_level = -1;
	xr_slots_used		= 0;
}
void					xr_level_destroy()
{
	for (int k=0; k<3; k++)	if (xr_mesh[k])	{ dGeomDestroy(xr_mesh[k]); xr_mesh[k] = 0; }
	for (u32 i=0; i<xr_slots.size(); i++)	xr_delete(xr_slots[i]);
	xr_slots.clear		(); xr_slots_used = 0;
}
// The contacts found ahead for this object, if nothing they depend on has changed
static xr_level_slot*	xr_level_use	(CPHObject* o, dGeomID space)
{
	if (!o || o->xr_level<0)	return 0;
	xr_level_slot&		s	= *xr_slots[o->xr_level];
	o->xr_level_taken	();
	if (!s.ready || s.space!=space)	return 0;
	static xr_vector<dGeomID>	now;
	now.clear			();
	xr_parts			(space,now);
	const int			parts	= int(now.size());
	bool				same	= now==s.parts;
	for (int p=0; p<parts && same; p++)	{ xr_touch t; xr_look(now[p],t); same = !memcmp(&t,&s.before[p],sizeof(t)); }
	if (!same)			{ xr_ph_checked[2]++; return 0; }
	if (xr_ph_check)	{
		dContact*		c	= xr_room[0];		// the helpers are done with it
		static xr_vector<xr_effect_call>	e;
		const int		n	= xr_level_ask(0,space,c,e);
		bool			ok	= n==int(s.found.size()) && e.size()==s.effects.size();
		for (int i=0; i<n && ok; i++)			ok = xr_same(c[i].geom,s.found[i].geom) && c[i].surface.mode==s.found[i].surface.mode;
		for (u32 i=0; i<e.size() && ok; i++)	ok = e[i].f==s.effects[i].f && e[i].T==s.effects[i].T && xr_same(e[i].c,s.effects[i].c);
		for (int p=0; p<parts; p++)	{ xr_touch t; xr_look(now[p],t); ok = ok && !memcmp(&t,&s.after[p],sizeof(t)); }
		xr_ph_checked[0]++; if (!ok)	xr_ph_checked[1]++;
	}
	for (int p=0; p<parts; p++)	xr_put(now[p],s.after[p]);
	for (u32 i=0; i<s.effects.size(); i++)	s.effects[i].f(s.effects[i].T,&s.effects[i].c);
	return				&s;
}
static int				xr_collide_pair	(dGeomID o1, dGeomID o2, dContact* c, int most)
{
	if (xr_ph_check && o1!=ph_world->GetMeshGeom())	{	// the level remembers the last time: not twice
		dContact*		d	= xr_room[1];
		const u64		t0	= CPU::QPC();
		xr_space_plain	= 1; const int n = dCollide(o1,o2,most,&d[0].geom,sizeof(dContact)); xr_space_plain = 0;
		const u64		t1	= CPU::QPC();
		const int		m	= dCollide(o1,o2,most,&c[0].geom,sizeof(dContact));
		xr_ph_pair[0]	+= t1-t0; xr_ph_pair[1] += CPU::QPC()-t1;
		bool			ok	= n==m;
		for (int i=0; i<n && ok; i++)	ok = xr_same(c[i].geom,d[i].geom);
		xr_ph_checked[3]++; if (!ok)	xr_ph_checked[4]++;
		return			m;
	}
	return				dCollide(o1,o2,most,&c[0].geom,sizeof(dContact));
}
#endif
#ifdef XR_PORT
dBodyID			xr_ph_alone		= 0;	// a search for room runs (PHActivationShape.cpp) that leaves all other bodies asleep: they are as solid as the level for it
#endif
IC static int CollideIntoGroup(dGeomID o1, dGeomID o2,dJointGroupID jointGroup,CPHIsland* world,const int &MAX_CONTACTS
#ifdef XR_PORT
	,CPHObject* xr_object=0
#endif
	)
{
	const int RS= 800+10;
	const int N = RS;
	
#ifdef XR_PORT
	static dContact xr_contacts[RS];
	dContact* contacts = xr_contacts;
#else
	static dContact contacts[RS];
#endif
	int	collided_contacts=0;
	// get the contacts up to a maximum of N contacts
	int n;
	
	VERIFY	(o1);
	VERIFY	(o2); 
	VERIFY(&contacts[0].geom);
#ifdef XR_PORT
	const int	xr_level	= o1==ph_world->GetMeshGeom();
	const u64	xr_t		= xr_profile?CPU::QPC():0;
#endif
#ifdef XR_PORT
	if (xr_level_slot* s = xr_level?xr_level_use(xr_object,o2):0)	{ n = int(s->found.size()); if (n) contacts = &s->found[0]; }
	else n	= xr_collide_pair(o1,o2,contacts,N);
#else
	n		= dCollide(o1, o2, N, &contacts[0].geom, sizeof(dContact));	
#endif
#ifdef XR_PORT
	if (xr_profile)	{ xr_ph_find[xr_level] += CPU::QPC()-xr_t; xr_ph_asked[xr_level]++; xr_ph_contacts[xr_level] += n; }
#endif

	if(n>N-1)
		n=N-1;
	int i;
	

	for(i = 0; i < n; ++i)
	{
		dContact				&c		=contacts[i];
		dContactGeom			&cgeom	=c.geom;
		dSurfaceParameters		&surface=c.surface;
		dGeomID					g1		=cgeom.g1;
		dGeomID					g2		=cgeom.g2;
		bool pushing_neg=	false;
		bool do_collide	=	true;
		dxGeomUserData* usr_data_1		=NULL;
		dxGeomUserData* usr_data_2		=NULL;
		u16				material_idx_1	=0;
		u16				material_idx_2	=0;

		surface.mu =1.f;// 5000.f;
		surface.soft_erp=1.f;//ERP(world_spring,world_damping);
		surface.soft_cfm=1.f;//CFM(world_spring,world_damping);
		surface.bounce = 0.01f;//0.1f;
		surface.bounce_vel =1.5f;//0.005f;
		usr_data_1 = retrieveGeomUserData(g1);
		usr_data_2 = retrieveGeomUserData(g2);
		///////////////////////////////////////////////////////////////////////////////////////////////////
		if(usr_data_2)	material_idx_2=usr_data_2->material;
		if(usr_data_1)	material_idx_1=usr_data_1->material;
		bool is_tri_1=dTriListClass == dGeomGetClass(g1);
		bool is_tri_2=dTriListClass == dGeomGetClass(g2);
		if(!is_tri_2&&!is_tri_1) surface.mode=0;
		if(is_tri_1) material_idx_1=(u16)surface.mode;
		if(is_tri_2) material_idx_2=(u16)surface.mode;
		SGameMtl* material_1=GMLib.GetMaterialByIdx(material_idx_1);
		SGameMtl* material_2=GMLib.GetMaterialByIdx(material_idx_2);
		////////////////params can be changed in callbacks//////////////////////////////////////////////////////////////////////////
		surface.mode =dContactApprox1|dContactSoftERP|dContactSoftCFM;
		float spring	=material_2->fPHSpring*material_1->fPHSpring*world_spring;
		float damping	=material_2->fPHDamping*material_1->fPHDamping*world_damping;
		surface.soft_erp=ERP(spring,damping);
		surface.soft_cfm=CFM(spring,damping);
		surface.mu=material_2->fPHFriction*material_1->fPHFriction;
		/////////////////////////////////////////////////////////////////////////////////////////////////


		Flags32	&flags_1=material_1->Flags;
		Flags32	&flags_2=material_2->Flags;

		if(is_tri_1)
		{
#pragma warning(push)
#pragma warning(disable:4245)
			if(material_1->Flags.test(SGameMtl::flSlowDown)&&!(usr_data_2->pushing_neg||usr_data_2->pushing_b_neg))
#pragma warning(pop)
			{
				dBodyID body=dGeomGetBody(g2);
				R_ASSERT2(body,"static - static collision !!!");
				if(material_1->Flags.test(SGameMtl::flLiquid))
				{
					add_contact_body_effector(body,c,material_1);
				}
				else
				{
					if(!usr_data_2 || !usr_data_2->ph_object || !usr_data_2->ph_object->IsRayMotion())
					{
						add_contact_body_effector(body,c,material_1);
					}
				}
				
			}
			if(material_1->Flags.test(SGameMtl::flPassable)) 
				do_collide=false;
		//	if(material_2->Flags.is(SGameMtl::flClimable)) 
		//		do_collide=false;
		}
		if(is_tri_2)
		{
#pragma warning(push)
#pragma warning(disable:4245)
			if(material_2->Flags.test(SGameMtl::flSlowDown)&&!(usr_data_1->pushing_neg||usr_data_1->pushing_b_neg))
#pragma warning(pop)
			{

				dBodyID body=dGeomGetBody(g1);
				R_ASSERT2(body,"static - static collision !!!");
				if(material_2->Flags.test(SGameMtl::flLiquid))
				{
					add_contact_body_effector(body,c,material_2);
				}
				else
				{
					if(!usr_data_1 || !usr_data_1->ph_object || !usr_data_1->ph_object->IsRayMotion())
					{
						add_contact_body_effector(body,c,material_2);
					}
				}

			}
			if(material_2->Flags.test(SGameMtl::flPassable)) 
				do_collide=false;

		}
	
		if(flags_1.test(SGameMtl::flBounceable)&&flags_2.test(SGameMtl::flBounceable))
		{
			surface.mode		|=	dContactBounce;
			surface.bounce_vel	=	_max(material_1->fPHBounceStartVelocity,material_2->fPHBounceStartVelocity);
			surface.bounce		=	_min(material_1->fPHBouncing,material_2->fPHBouncing);
		}
		/////////////////////////////////////////////////////////////////////////////////////////////////
		if(usr_data_2&&usr_data_2->object_callbacks){
			usr_data_2->object_callbacks->Call(do_collide,false,c,material_1,material_2);
		}

		if(usr_data_1&&usr_data_1->object_callbacks){
			usr_data_1->object_callbacks->Call(do_collide,true,c,material_1,material_2);
		}

		if(usr_data_2){
			usr_data_2->pushing_b_neg	=	usr_data_2->pushing_b_neg	&& !GMLib.GetMaterialByIdx(usr_data_2->b_neg_tri->material)->Flags.test(SGameMtl::flPassable);
			usr_data_2->pushing_neg		=	usr_data_2->pushing_neg		&& !GMLib.GetMaterialByIdx(usr_data_2->neg_tri->material)->Flags.test(SGameMtl::flPassable);
			pushing_neg=usr_data_2->pushing_b_neg||usr_data_2->pushing_neg;
			if(usr_data_2->ph_object){
				usr_data_2->ph_object->InitContact(&c,do_collide,material_idx_1,material_idx_2);
			}

		}
		///////////////////////////////////////////////////////////////////////////////////////
		if(usr_data_1){ 
			usr_data_1->pushing_b_neg	=	usr_data_1->pushing_b_neg	&& !GMLib.GetMaterialByIdx(usr_data_1->b_neg_tri->material)->Flags.test(SGameMtl::flPassable);
			usr_data_1->pushing_neg		=	usr_data_1->pushing_neg		&& !GMLib.GetMaterialByIdx(usr_data_1->neg_tri->material)->Flags.test(SGameMtl::flPassable);
			pushing_neg=usr_data_1->pushing_b_neg||usr_data_1->pushing_neg;
			if(usr_data_1->ph_object){
				usr_data_1->ph_object->InitContact(&c,do_collide,material_idx_1,material_idx_2);

			}
		}


		if	(pushing_neg)
			surface.mu=dInfinity;
		if	(do_collide && collided_contacts<MAX_CONTACTS)
		{
			++collided_contacts;
			#ifdef DEBUG
				DBG_DrawContact(c);
			#endif
			dJointID contact_joint	= dJointCreateContact(0, jointGroup, &c);
			world->ConnectJoint(contact_joint);
#ifdef XR_PORT
			if (xr_ph_alone)	{
				const dBodyID	b1 = dGeomGetBody(g1), b2 = dGeomGetBody(g2);
				dJointAttach	(contact_joint, b1==xr_ph_alone?b1:0, b2==xr_ph_alone?b2:0);
			} else
#endif
			dJointAttach			(contact_joint, dGeomGetBody(g1), dGeomGetBody(g2));
		}
	}
	return collided_contacts;
}
void NearCallback(CPHObject* obj1,CPHObject* obj2, dGeomID o1, dGeomID o2)
{	
	
	CPHIsland* island1=obj1->DActiveIsland();
	CPHIsland* island2=obj2->DActiveIsland();
	obj2->near_callback(obj1);
	int MAX_CONTACTS=-1;
	if(!island1->CanMerge(island2,MAX_CONTACTS)) return;
	if(CollideIntoGroup(o1,o2,ContactGroup,island1,MAX_CONTACTS)!=0)
	{	
#ifdef XR_PORT
		if (xr_ph_alone)	return;
#endif
		obj1->MergeIsland(obj2);
		if(!obj2->is_active())obj2->EnableObject(obj1);
	}
}
void CollideStatic(dGeomID o2,CPHObject* obj2)
{
	
	CPHIsland* island2=obj2->DActiveIsland();
	CollideIntoGroup(ph_world->GetMeshGeom(),o2,ContactGroup,island2,island2->MaxJoints()
#ifdef XR_PORT
		,obj2
#endif
		);
}




//half square time

/*
void BodyCutForce(dBodyID body)
{
dReal linear_limit=l_limit;
//applyed force
const dReal* force=	dBodyGetForce(body);

//body mass
dMass m;
dBodyGetMass(body,&m);

//accceleration correspondent to the force
dVector3 a={force[0]/m.mass,force[1]/m.mass,force[2]/m.mass};

//current velocity
const dReal* start_vel=dBodyGetLinearVel(body);

//velocity adding during one step
dVector3 add_vel={a[0]*fixed_step,a[1]*fixed_step,a[2]*fixed_step};

//result velocity
dVector3 vel={start_vel[0]+add_vel[0],start_vel[1]+add_vel[1],start_vel[2]+add_vel[2]};

//result velocity magnitude
dReal speed=dSqrt(dDOT(vel,vel));

if(speed>linear_limit) //then we need to cut applied force
{
//solve the triangle - cutted velocity - current veocity - add velocity 
//to find cutted adding velocity

//add_vell magnitude
dReal add_speed=dSqrt(dDOT(add_vel,add_vel));

//current velocity magnitude
dReal start_speed=dSqrt(dDOT(start_vel,start_vel));

//cosinus of the angle between vel ang add_vell
dReal cosinus1=dFabs(dDOT(add_vel,start_vel)/start_speed/add_speed);

dReal cosinus1_2=cosinus1*cosinus1;
if(cosinus1_2>1.f)
cosinus1_2=1.f;
dReal cutted_add_speed;
if(cosinus1_2==1.f)
cutted_add_speed=linear_limit-start_speed;
else
{
//sinus 
dReal sinus1_2=1.f-cosinus1_2;


dReal sinus1=dSqrt(sinus1_2);


//sinus of the angle between cutted velocity and adding velociity (sinus theorem)
dReal sinus2=sinus1/linear_limit*start_speed;
dReal sinus2_2=sinus2*sinus2;
if(sinus2_2>1.f)sinus2_2=1.f;

dReal cosinus2_2=1.f-sinus2_2;
dReal cosinus2=dSqrt(cosinus2_2);

//sinus of 180-ang1-ang2
dReal sinus3=sinus1*cosinus2+cosinus1*sinus2;

//cutted adding velocity magnitude (sinus theorem)

cutted_add_speed=linear_limit/sinus1*sinus3;
}
//substitude force

dBodyAddForce(body,
cutted_add_speed/add_speed/fixed_step*m.mass*add_vel[0]-force[0],
cutted_add_speed/add_speed/fixed_step*m.mass*add_vel[1]-force[1],
cutted_add_speed/add_speed/fixed_step*m.mass*add_vel[2]-force[2]	  
);
}

}
*/
//limit for angular accel
void dBodyAngAccelFromTorqu(const dBodyID body, dReal* ang_accel, const dReal* torque){
	dMass m;
	dMatrix3 invI;
	dBodyGetMass(body,&m);
	dInvertPDMatrix (m.I, invI, 3);
	dMULTIPLY1_333(ang_accel,invI, torque);
}
void FixBody(dBodyID body,float ext_param,float mass_param)
{
	dMass m;
	dMassSetSphere(&m,1.f,ext_param);
	dMassAdjust(&m,mass_param);
	dBodySetMass(body,&m);
	dBodySetGravityMode(body,0);
	dBodySetLinearVel(body,0,0,0);
	dBodySetAngularVel(body,0,0,0);
	dBodySetForce(body,0,0,0);
	dBodySetTorque(body,0,0,0);
}
void FixBody(dBodyID body)
{
	FixBody(body,fix_ext_param,fix_mass_param);
}


void BodyCutForce(dBodyID body,float l_limit,float w_limit)
{
	const dReal wa_limit=w_limit/fixed_step;
	const dReal* force=	dBodyGetForce(body);
	dReal force_mag=dSqrt(dDOT(force,force));

	//body mass
	dMass m;
	dBodyGetMass(body,&m);

	dReal force_limit =l_limit/fixed_step*m.mass;

	if(force_mag>force_limit)
	{
		dBodySetForce(body,
			force[0]/force_mag*force_limit,
			force[1]/force_mag*force_limit,
			force[2]/force_mag*force_limit
			);
	}


	const dReal* torque=dBodyGetTorque(body);
	dReal torque_mag=dSqrt(dDOT(torque,torque));

	if(torque_mag<0.001f) return;

	dMatrix3 tmp,invI,I;

	// compute inertia tensor in global frame
	dMULTIPLY2_333 (tmp,m.I,body->R);
	dMULTIPLY0_333 (I,body->R,tmp);

	// compute inverse inertia tensor in global frame
	dMULTIPLY2_333 (tmp,body->invI,body->R);
	dMULTIPLY0_333 (invI,body->R,tmp);

	//angular accel
	dVector3 wa;
	dMULTIPLY0_331(wa,invI,torque);
	dReal wa_mag=dSqrt(dDOT(wa,wa));

	if(wa_mag>wa_limit)
	{
		//scale w 
		for(int i=0;i<3;++i)wa[i]*=wa_limit/wa_mag;
		dVector3 new_torqu;

		dMULTIPLY0_331(new_torqu,I,wa);

		dBodySetTorque 
			(
			body,
			new_torqu[0],
			new_torqu[1],
			new_torqu[2]
			);
	}
}

void dMassSub(dMass *a,const dMass *b)
{
	int i;
	VERIFY (a && b);
	dReal denom = dRecip (a->mass-b->mass);
	for (i=0; i<3; ++i) a->c[i] = (a->c[i]*a->mass - b->c[i]*b->mass)*denom;
	a->mass-=b->mass;
	for (i=0; i<12; ++i) a->I[i] -= b->I[i];
}


////Energy of non Elastic collision;
//body - static case
float E_NlS(dBodyID body,const dReal* norm,float norm_sign)//if body c.geom.g1 norm_sign + else -
{													 //norm*norm_sign - to body
	const dReal* vel=dBodyGetLinearVel(body);
	dReal prg=-dDOT(vel,norm)*norm_sign;
	prg=prg<0.f ? prg=0.f : prg;
	dMass mass;
	dBodyGetMass(body,&mass);
	return mass.mass*prg*prg/2;
}

//body - body case
float E_NLD(dBodyID b1,dBodyID b2,const dReal* norm)// norm - from 2 to 1
{
	dMass m1,m2;
	dBodyGetMass(b1,&m1);dBodyGetMass(b2,&m2);
	const dReal* vel1   =dBodyGetLinearVel(b1);
	const dReal* vel2   =dBodyGetLinearVel(b2);

	dReal vel_pr1=dDOT(vel1,norm);
	dReal vel_pr2=dDOT(vel2,norm);

	if(vel_pr1>vel_pr2) return 0.f; //exit if the bodies are departing

	dVector3 impuls1={vel1[0]*m1.mass,vel1[1]*m1.mass,vel1[2]*m1.mass};
	dVector3 impuls2={vel2[0]*m2.mass,vel2[1]*m2.mass,vel2[2]*m2.mass};

	dVector3 c_mas_impuls={impuls1[0]+impuls2[0],impuls1[1]+impuls2[1],impuls1[2]+impuls2[2]};
	dReal cmass=m1.mass+m2.mass;
	dVector3 c_mass_vel={c_mas_impuls[0]/cmass,c_mas_impuls[1]/cmass,c_mas_impuls[2]/cmass};

	dReal c_mass_vel_prg=dDOT(c_mass_vel,norm);

	dReal kin_energy_start=vel_pr1*vel_pr1*m1.mass/2.f+vel_pr2*vel_pr2*m2.mass/2.f;
	dReal kin_energy_end=c_mass_vel_prg*c_mass_vel_prg*cmass/2.f;

	return (kin_energy_start-kin_energy_end);
}
float E_NL(dBodyID b1,dBodyID b2,const dReal* norm)
{
	VERIFY(b1||b2);
	if(b1)
	{
		if(b2)return E_NLD(b1,b2,norm);else return  E_NlS(b1,norm,1);
	}else return E_NlS(b2,norm,-1);
}
void ApplyGravityAccel(dBodyID body,const dReal* accel)
{
	dMass m;
	dBodyGetMass(body,&m);
	dBodyAddForce(body,accel[0]*m.mass,accel[1]*m.mass,accel[2]*m.mass);
}

const dReal* dJointGetPositionContact(dJointID joint)
{
	VERIFY2(dJointGetType(joint)==dJointTypeContact,"not a contact!");
	dxJointContact* c_joint=(dxJointContact*)joint;
	return c_joint->contact.geom.pos;

}
