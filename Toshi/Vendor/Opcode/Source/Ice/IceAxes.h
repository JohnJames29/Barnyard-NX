///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 *	Contains axes definition.
 *	\file		IceAxes.h
 *	\author		Pierre Terdiman
 *	\date		January, 29, 2000
 */
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Include Guard
#ifndef __ICEAXES_H__
#define __ICEAXES_H__

	enum PointComponent
	{
		ICE_X					= 0,
		ICE_Y					= 1,
		ICE_Z					= 2,
		ICE_W					= 3,

		_FORCE_DWORD		= 0x7fffffff
	};

	enum AxisOrder
	{
		AXES_XYZ			= (ICE_X)|(ICE_Y<<2)|(ICE_Z<<4),
		AXES_XZY			= (ICE_X)|(ICE_Z<<2)|(ICE_Y<<4),
		AXES_YXZ			= (ICE_Y)|(ICE_X<<2)|(ICE_Z<<4),
		AXES_YZX			= (ICE_Y)|(ICE_Z<<2)|(ICE_X<<4),
		AXES_ZXY			= (ICE_Z)|(ICE_X<<2)|(ICE_Y<<4),
		AXES_ZYX			= (ICE_Z)|(ICE_Y<<2)|(ICE_X<<4),

		AXES_FORCE_DWORD	= 0x7fffffff
	};

	class ICEMATHS_API Axes
	{
		public:

		inline_			Axes(AxisOrder order)
						{
							mAxis0 = (order   ) & 3;
							mAxis1 = (order>>2) & 3;
							mAxis2 = (order>>4) & 3;
						}
		inline_			~Axes()		{}

				udword	mAxis0;
				udword	mAxis1;
				udword	mAxis2;
	};

#endif // __ICEAXES_H__
