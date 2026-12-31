#include "ecu.h"
#include "src/DMA-proto/pollhelper.h"

ecu::ecu()
{
    readThread = new QThread();
    //connect(this_thread, &QThread::started, this, &controller::loop, Qt::QueuedConnection);
    connect(this, &ecu::destroyed, readThread, &QThread::quit);
    connect(readThread, &QThread::finished, readThread, &QThread::deleteLater);
    moveToThread(readThread);
    readThread->start();

    // for(auto _ECUmodel : qAsConst(AvailModels))
    // {
    //     _ECUmodel->moveToThread(readThread);
    // }

    // for(auto proto : qAsConst(availProtos))
    // {
    //     proto->moveToThread(readThread);
    // }

    qDebug() << "=========== ecu:: ================ QThread::readThread" << readThread << "  \\  QThread::thread" << thread();
}

ecu::~ecu()
{
    qDebug() << "=========== ~ecu ================";
    //pollTimer->deleteLater();
}

QMap<ecuModelType, QString> *ecu::getAvailModels()
{
    return &AvailModels;
}

void ecu::ECU_DeviceHasLeft()
{
    selectedDMAproto->stopLog();
    selectedDevComm->disconnect();
    selectedDevComm->close();

    delete selectedDevComm;

    selectedDMAproto->p_devComm = nullptr;

    emit sigECU_deviceHasStopped();
}

void ecu::setSelectedECUcommDevice(comm_device_interface *DevComm)
{
    qDebug()<< Q_FUNC_INFO << "comm_device_interface" << DevComm << ", selectedDMAproto" << selectedDMAproto;

    if (selectedDMAproto != nullptr  )
    {
        selectedDMAproto->stopLog();
        selectedDMAproto->p_devComm = DevComm;
    }

    if(selectedDevComm != nullptr)
    {
        selectedDevComm->close();
        selectedDevComm->disconnect();
        selectedDevComm->deleteLater();
        qDebug()<< Q_FUNC_INFO << DevComm;
    }
    // else {
    // return;
    // }

    selectedDevComm = DevComm;

    qDebug()<< Q_FUNC_INFO << "selectedDevComm" << selectedDevComm << ", selectedDMAproto" << selectedDMAproto;
    // emit ecuConnected(false);
}

void ecu::setECUmodelType(ecuModelType _ECUmodelType)
{
    qDebug()<< Q_FUNC_INFO << "_ECUmodelType" << (int)_ECUmodelType << ", selectedDMAproto" << selectedDMAproto;

    if (selectedECUmodel != nullptr  )
    {
        if (selectedECUmodel->type == _ECUmodelType  )
        {
            return;
        }
        selectedECUmodel->deleteLater();
    }

    switch (_ECUmodelType) {
    case ecuModelType::EVO7_9_ECU_Model:
        selectedECUmodel = new evo7_ECUmodel(this);
        break;
    case ecuModelType::EVO_X_ECU_Model:
        selectedECUmodel = new evoX_ECUmodel(this);
        break;
    default:
        break;

    }

    emit sigAvailECU_Protos(&(selectedECUmodel->availProtos));
}

void ecu::setDMAproto(DMA_ProtoType _DMAprotoType)
{
    qDebug()<< Q_FUNC_INFO << "selectedDMAproto" << selectedDMAproto << ", selectedDevComm" << selectedDevComm;

    if (selectedDMAproto != nullptr  )
    {
        selectedDMAproto->stopLog();
        selectedDMAproto->disconnect_();

        if (selectedDMAproto->type == _DMAprotoType  )
        {
            return;
        }
        selectedDMAproto->deleteLater();
    }

    switch (_DMAprotoType) {
    case DMA_ProtoType::jcsbanks:
        selectedDMAproto = new jcsbanksDMA(selectedDevComm);
        break;
    case DMA_ProtoType::nanner55:
        selectedDMAproto = new stockDMA(selectedDevComm);
        break;
    case DMA_ProtoType::tephraX:
        selectedDMAproto = new evoXcan(selectedDevComm);      // Evo X over CAN (Mode 23 / 3D)
        break;
    default:
        break;
    }

    selectedDMAprotoType = _DMAprotoType;

    qDebug()<< Q_FUNC_INFO << "selectedDMAproto" << selectedDMAproto << ", selectedDevComm" << selectedDevComm;
}

bool ecu::connectDMA(bool state)
{
    //qDebug() << "=========== ecu::connectDMA ================ devComm:" << devComm;
    if (state)
    {
        if (selectedDMAproto->connect_())
        {
            QByteArray a = selectedDMAproto->directDMAread( selectedECUmodel->ptr_calID, selectedECUmodel->calIDsize);                        //читаем номер калибровки
            if ( !a.isEmpty() )
            {
                QString romID = QString::number( qFromBigEndian<quint32>(a.data()), 16 );
                qDebug() << "=========== ecu::connectDMA ================ romID:" << romID;
                qInfo().noquote() << QString("ECU identified: ROM ID %1").arg(romID);
                emit Log("romID: " + romID);
                if (ecuDef.fromROMID(romID))
                {
                    qInfo().noquote() << QString("Connected. Definition file for ROM %1 loaded - open the Map manager tab to see the maps.").arg(romID);
                    emit ecuConnected(true);
                    return true;
                }
                else
                {
                    qDebug() << "XML NOT FOUND for romID" << romID;
                    qWarning().noquote() << QString("No definition file found for ROM %1. Put %1-elm.xml (or %1.xml) in the xml folder next to livemap.exe.").arg(romID);
                    emit Log("xml not found");
                }
            }
            else
                qWarning().noquote() << "The ECU woke up but did not return its ROM ID. Try again; if it keeps happening, check the adapter and ignition.";
                emit Log("failure get ECU rom id");
        }
        else
            qWarning().noquote() << "Could not start a session with the ECU. See the messages above for the reason.";
            emit Log("failure get ECU DMA connect");
    }
    else
    {
        qDebug() << "=========== ecu::disconnectDMA ================";
        qInfo().noquote() << "Disconnecting from the ECU...";
        selectedDMAproto->stopLog();
        QThread::msleep(1000);               // костыль
        ecuDef.reset();
        // ecu_model->ecuDef.reset();
        emit ecuConnected(false);
    }
    selectedDMAproto->disconnect_();
    return false;
}

void ecu::startLog()
{
    // Relay the live values so other widgets (the ECU wideband gauge) can use them too.
    connect(selectedDMAproto, &DMA_proto::logReady, this, &ecu::logReady, Qt::UniqueConnection);
    selectedDMAproto->startLog(&ecuDef.ramMut);
    // DMAproto->startLog(&ecu_model->ecuDef.ramMut);
}

void ecu::stopLog()
{
    selectedDMAproto->stopLog();
}

void ecu::updateRAM(offsetMemory memory)
{
    //    qDebug() << "=========== ecu::updateRAM ================ sender()->thread:" << sender()->thread();

    selectedDMAproto->updateRAM(memory);
}

void ecu::RAMreset()
{
    selectedDMAproto->RAMreset(ecuDef.ramMut.DEAD_var, 0);
    // DMAproto->RAMreset(ecu_model->ecuDef.ramMut.DEAD_var, 0);
}

mapDefinition *ecu::getMap(Map *declMap)
{
    //qDebug()<<"ecuDefinition::getMap"<<declMap->Name;
    //if(declMap->rom_scaling._storagetype == Storagetype::undef || declMap->rom_scaling._storagetype == Storagetype::bloblist)
    //    return &mapDefinition();
    mapDefinition *defMap = new mapDefinition;
    defMap->declMap = declMap;
    if(declMap->X_axis.addr != 0)
        defMap->X_axis = selectedDMAproto->directDMAread(declMap->X_axis.addr, declMap->X_axis.byteSize());   // читаем оси
    if(declMap->Y_axis.addr != 0)
        defMap->Y_axis = selectedDMAproto->directDMAread(declMap->Y_axis.addr, declMap->Y_axis.byteSize());
    defMap->Map = selectedDMAproto->directDMAread(declMap->addr, declMap->byteSize());
    //emit gettedMap(defMap);
    return defMap;
}

void ecu::setLogRate(int freqRate)
{
    //pollTimer->setInterval(1/freqRate);
    ((pollHelper*)selectedDMAproto)->setLogRate(1/freqRate);
}

void ecu::test()
{
    //===================================================================================================
    if (!ecuDef.fromROMID("90550001"))
    {
        selectedDMAproto->disconnect_();
        qDebug() << "XML NOT FOUND!!!!!!!!!!!!!!!!!!!!!!!!!";
        emit Log("xml not found");
    }
    //==================================================================================================
    emit s_test();
}
