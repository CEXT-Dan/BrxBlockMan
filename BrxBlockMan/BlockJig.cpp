#include "stdafx.h"
#include "BlockJig.h"

AutoSysVar::AutoSysVar()
{
    resbuf rb{};
    if (acedGetVar(_T("ROLLOVERTIPS"), &rb) == RTNORM)
    {
        m_oldRolloverTips = rb.resval.rint;
        rb.resval.rint = 0;
        acedSetVar(_T("ROLLOVERTIPS"), &rb);
    }
    if (acedGetVar(_T("QUADDISPLAY"), &rb) == RTNORM)
    {
        m_oldQuadDisplay = rb.resval.rint;
        rb.resval.rint = 0;
        acedSetVar(_T("QUADDISPLAY"), &rb);
    }
}

AutoSysVar::~AutoSysVar()
{
    resbuf rb{};
    rb.restype = RTSHORT;
    rb.resval.rint = m_oldRolloverTips;
    acedSetVar(_T("ROLLOVERTIPS"), &rb);
    rb.resval.rint = m_oldQuadDisplay;
    acedSetVar(_T("QUADDISPLAY"), &rb);
}

//---------------------------------------------------------------------
// BlockJig 
BlockJig::BlockJig(const AcDbObjectId& btrid, double scale, double rotation)
    : m_pRef(std::make_unique<AcDbBlockReference>(AcGePoint3d::kOrigin, btrid))
{
    m_pRef->setDatabaseDefaults();
    AcGeMatrix3d matUcs;
    acedGetCurrentUCS(matUcs);
    matUcs *= AcGeMatrix3d::rotation(rotation, AcGeVector3d::kZAxis);
    matUcs *= AcGeMatrix3d::scaling(scale);
    m_pRef->transformBy(matUcs);
    s_pActiveJig = this;
    acedRegisterWatchWinMsg(BlockJig::watchWinMsgFn);
}

BlockJig::~BlockJig()
{
    acedRemoveWatchWinMsg(BlockJig::watchWinMsgFn);
    if (s_pActiveJig == this)
        s_pActiveJig = nullptr;
}

void BlockJig::watchWinMsgFn(const MSG* pMsg)
{
    if (pMsg->message == WM_KEYDOWN && !(pMsg->lParam & 0x40000000) && s_pActiveJig != nullptr)
    {
        constexpr double kRotateStep = std::numbers::pi / 4.0; // 45 degrees in radians
        switch (pMsg->wParam)
        {
            case VK_RIGHT:
                s_pActiveJig->rotateBy(-kRotateStep);
                break;
            case VK_LEFT:
                s_pActiveJig->rotateBy(kRotateStep);
                break;
            default:
                break;
        }
    }
}

void BlockJig::rotateBy(double angleRad)
{
    if (!m_pRef)
        return;
    const auto rotMat = AcGeMatrix3d::rotation(angleRad, m_pRef->normal(), m_curpnt);
    m_pRef->transformBy(rotMat);
    m_bForceUpdate = true;
    update();
    acedRedraw(nullptr, 1);
}

AcEdJig::DragStatus BlockJig::sampler()
{
    if (m_bForceUpdate)
    {
        m_bForceUpdate = false;
        return AcEdJig::kNormal;
    }
    AcGePoint3d tempPt;
    setUserInputControls(AcEdJig::kAccept3dCoordinates);
    if (auto result = acquirePoint(tempPt); result == AcEdJig::kNormal)
    {
        if (tempPt.isEqualTo(m_curpnt))
            return AcEdJig::kNoChange;
        m_curpnt = tempPt;
        return AcEdJig::kNormal;
    }
    else
    {
        return result;
    }
}

Adesk::Boolean BlockJig::update()
{
    return (m_pRef->setPosition(m_curpnt) == Acad::eOk) ? Adesk::kTrue : Adesk::kFalse;
}

AcDbEntity* BlockJig::entity() const
{
    return m_pRef.get();
}

Acad::PromptStatus BlockJig::doit()
{
    setDispPrompt(_T("\nInsertion Point (Left/Right arrows to rotate 45°): "));
    return (drag() == AcEdJig::kNormal) ? Acad::eNormal : Acad::eFailed;
}

//---------------------------------------------------------------------
// BlockJigScale
BlockJigScale::BlockJigScale(const AcDbObjectId& btrid, const AcGePoint3d& pos, double scale)
{
    m_pos = pos;
    m_curScale = scale;
    m_pRef.reset(new AcDbBlockReference(m_pos, btrid));
    m_pRef->setDatabaseDefaults();
    m_baseMat = m_pRef->blockTransform();
    AcGeMatrix3d matUcs;
    acedGetCurrentUCS(matUcs);
    m_baseMat = m_baseMat * matUcs;
    m_refDist = m_curScale;
    if (m_refDist < 1e-4)
        m_refDist = 1.0;
}

AcEdJig::DragStatus BlockJigScale::sampler(void)
{
    setSpecialCursorType(AcEdJig::kRubberBand);
    setUserInputControls(AcEdJig::kNullResponseAccepted);
    if (auto result = acquireDist(m_curScale, m_pos); result == AcEdJig::kCancel)
        return AcEdJig::kCancel;
    return AcEdJig::kNormal;
}

Adesk::Boolean BlockJigScale::update(void)
{
    if (m_curScale < 1e-6)
        m_curScale = 1e-6;
    double totalScaleFactor = m_curScale / m_refDist;
    AcGeMatrix3d scaleMat = AcGeMatrix3d::scaling(totalScaleFactor, m_pos);
    m_pRef->setBlockTransform(scaleMat * m_baseMat);
    return kTrue;
}

AcDbEntity* BlockJigScale::entity(void) const
{
    return m_pRef.get();
}

Acad::PromptStatus BlockJigScale::doit(void)
{
    setDispPrompt(_T("\nSpecify scale factor: "));
    DragStatus stat = drag();
    if (stat == AcEdJig::kNormal)
        return Acad::eNormal;
    return Acad::eFailed;
}

const double BlockJigScale::getScale() const
{
    return m_curScale;
}

//---------------------------------------------------------------------
// BlockJigRotate 
BlockJigRotate::BlockJigRotate(const AcDbObjectId& btrid, const AcGePoint3d& pos, double rotation, double scale)
{
    m_pos = pos;
    m_curAng = rotation;
    m_prevAng = 0.0;
    m_pRef.reset(new AcDbBlockReference(m_pos, btrid));
    m_pRef->setDatabaseDefaults();
    AcGeMatrix3d matUcs;
    acedGetCurrentUCS(matUcs);
    AcGePoint3d ucsOrigin;
    AcGeVector3d xAxis, yAxis, zAxis;
    matUcs.getCoordSystem(ucsOrigin, xAxis, yAxis, zAxis);
    m_normal = zAxis;
    AcGeMatrix3d scaleMat = AcGeMatrix3d::scaling(scale, m_pos);
    AcGeMatrix3d rotMat = AcGeMatrix3d::rotation(rotation, m_normal, m_pos);
    m_pRef->transformBy(rotMat * scaleMat);
    m_baseMat = m_pRef->blockTransform();
    m_baseMat = m_baseMat * matUcs;
}

AcEdJig::DragStatus BlockJigRotate::sampler(void)
{
    setSpecialCursorType(AcEdJig::kRubberBand);
    setUserInputControls(AcEdJig::kNullResponseAccepted);
    if (auto result = acquireAngle(m_curAng, m_pos); result == AcEdJig::kCancel)
        return AcEdJig::kCancel;
    return AcEdJig::kNormal;
}

Adesk::Boolean BlockJigRotate::update(void)
{
    AcGeMatrix3d dynamicRot = AcGeMatrix3d::rotation(m_curAng, m_normal, m_pos);
    m_pRef->setBlockTransform(dynamicRot * m_baseMat);
    return kTrue;
}

AcDbEntity* BlockJigRotate::entity(void) const
{
    return m_pRef.get();
}

Acad::PromptStatus BlockJigRotate::doit(void)
{
    setDispPrompt(_T("\nSpecify rotation angle: "));
    DragStatus stat = drag();
    if (stat == AcEdJig::kNormal)
        return Acad::eNormal;
    return Acad::eFailed;
}

const double BlockJigRotate::getRotation() const
{
    return m_curAng;
}
