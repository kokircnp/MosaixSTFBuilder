#include <cstring>
#include <stdexcept>
#include <algorithm>
#include <iomanip>
#include <iostream>
#include <chrono>
#include <stdexcept>
#include <functional>
#include <thread>
#include <cassert>
#include <numeric>
#include <unordered_map>
#include <sstream>
#include <sys/time.h>

#include <fairmq/runDevice.h>

#include "utility/HexDump.h"
#include "utility/MessageUtil.h"

#include "SubTimeFrameHeader.h"
#include "MosaixSTFBuilder.h"
#include "AmQStrTdcData.h"

namespace STF  = SubTimeFrame;

//______________________________________________________________________________
MosaixSTFBuilder::MosaixSTFBuilder()
    : fair::mq::Device()
{
    mdebug = false;
}

//______________________________________________________________________________
void MosaixSTFBuilder::BuildFrame(FairMQMessagePtr& msg, int index)
{
    namespace Data = AmQStrTdc::Data;
    using Word     = Data::Word;
    std::size_t offset = 0;

    (void)index;

    if(mdebug) {
        LOG(debug)
                << " buildframe STF = " << fSTFSequenceNumber << " HBF = " << fHBFCounter << "\n"
                << " input payload entries = " << fInputPayloads.size()
                << " offset " << offset << std::endl;
    }

    auto msgBegin  = reinterpret_cast<Word*>(msg->GetData());
    auto msgSize   = msg->GetSize();
    auto nWord     = msgSize / sizeof(Word);

    if(mdebug) {
    
        LOG(debug) << " msg size " << msgSize << " bytes " << nWord << " words" << std::endl;
        {
            std::for_each(reinterpret_cast<Word*>(msgBegin),
                          msgBegin+nWord,
                          ::HexDump{4});
        }
    }

    for (long unsigned int i = 0 ; i < nWord ; ++i) {
        auto word = reinterpret_cast<Data::Bits*>(msgBegin+i);

        uint8_t h = word->head;

        if(mdebug)
            LOG(debug) << " head = " << std::hex << static_cast<uint16_t>(h) << std::dec << std::endl;

        bool isHeadValid = false;
        for (auto validHead : {  Data::Data, Data::Heartbeat, Data::Heartbeat2nd, Data::Trailer,
				 Data::ThrottlingT1Start, Data::ThrottlingT1End,
				 Data::ThrottlingT2Start, Data::ThrottlingT2End  }) {
	  if (h == validHead) isHeadValid = true;
        }

	//	LOG(warn) << std::hex << "raw = " << word->raw << std::dec << std::endl;

        if (!isHeadValid) {
            static int limit_counter = 0;
	    if (limit_counter < 10) {
                LOG(warn)   << " " << i << " " << offset << " unknown head = " << std::hex << static_cast<uint16_t>(h)
			    << " " << word->raw << std::dec << std::endl;
	        limit_counter++;
	    }
	    //	    continue;
        }

	// in case of one delimiter...
	
	if(hbf_flag == 1){
	  
	  if ( h != Data::Heartbeat2nd ) {
	    LOG(warn) << "Only the first delimiter comes...: " << std::hex << word->raw;	    
	    offset       =  i+1;
	    hbf_flag = 0;
	    continue;
	  }
	}
	/////
	
	//check Heartbeat delimiter
        if ((h == Data::Heartbeat) || (h == Data::Heartbeat2nd)) {

	    if (h == Data::Heartbeat) {
                fdelimiterFrameId = word->hbframe & 0xFFFFFF;
		hbf_flag++;

		//LOG(debug) << " 1st delimiter comes " << std::hex << word->hbframe << ", raw = " << word->raw;

		uint16_t throttlingIn1 = (word->hbflag >> 7) & 0x01; 
		uint16_t throttlingIn2 = (word->hbflag >> 6) & 0x01;
		fThrottlingIn  = fThrottlingIn || (throttlingIn1 || throttlingIn2); // 01
		fThrottlingOut = fThrottlingOut || ((word->hbflag >> 4) & 0x02); // 10	

                continue;

            } else if ((h == Data::Heartbeat2nd) && (hbf_flag == 1)) {
	        //LOG(debug) << " 2nd delimiter comes  h = " << std::hex << static_cast<uint16_t>(h) 
	        //			   << ", raw = " << word->raw;
		hbf_flag++;
            } else if ((h == Data::Heartbeat2nd) && (hbf_flag == 0)) {
	        LOG(warn) << "Only second HBF delimiter comes...";
	        offset       =  i+1;
	        hbf_flag = 0;
	        continue;
            }
	    
	    ///
	    if( (h == Data::Heartbeat2nd) &&  (fHBFCounter==0) ){
	      auto rdelim = fdelimiterFrameId % fMaxHBF;
	      // LOG(debug) << "rdelim:   "<< rdelim;
	      // LOG(debug) << "hbfframe : "<< fdelimiterFrameId;
	      // LOG(debug) << "fMaxHBF: "<< fMaxHBF;	      	      

	      if(rdelim != 0){
		offset   = i+1;
		hbf_flag = 0;
		LOG(warn) << "(HBF % fMaxHBF) != 0:  HBF = " << fdelimiterFrameId
			   << " fMaxHBF = " << fMaxHBF;
	        continue;
	      }
	    }
	    ///
	    
            if (fTimeFrameIdType == TimeFrameIdType::FirstHeartbeatDelimiter) {
	      // first heartbeat delimiter or first spill-off delimiter
                if (fSTFId<0) {
                    fSTFId = fdelimiterFrameId;
                }
            } else { // last heartbeat delimiter or last spill-off delimiter, or sequence number
                fSTFId = fdelimiterFrameId;
            }

            if(mdebug) {
                LOG(debug) << " Fill " << std::setw(10) << offset << " -> " << std::setw(10) << i << " : " << std::hex << word->raw << std::dec;
            }

            auto first = msgBegin + offset;
            auto last  = msgBegin + i;
            offset     = i+1;

            FillData(first, last);
	    hbf_flag = 0;
	    
            if ( h == Data::Heartbeat2nd ) {
                ++fHBFCounter;

                if (fSplitMethod == 0) {

                    if ((fHBFCounter % fMaxHBF == 0) && (fHBFCounter>0)) {
                        FinalizeSTF();
		    }
                }
            }
        }
    }

    if (offset < nWord) { 
        fInputPayloads.insert(fInputPayloads.end(),
                              std::make_move_iterator(msgBegin + offset),
                              std::make_move_iterator(msgBegin + nWord));	
    }
}

//______________________________________________________________________________
void
MosaixSTFBuilder::FillData(AmQStrTdc::Data::Word* first, AmQStrTdc::Data::Word* last)
{
    namespace Data = AmQStrTdc::Data;
    // construct send buffer with remained data on heap buf + first...last
    auto buf  = std::make_unique<decltype(fInputPayloads)>(std::move(fInputPayloads));

    /* for data */
    if ( (last != first) && (hbf_flag == 2) ) { 
      // buf[data] + first...last[first delimiter, second delimiter] 
      // or buf[data] + first...last[data + first delimiter, second delimiter]
      // insert new data to send buffer
      buf->insert(buf->end(), std::make_move_iterator(first), std::make_move_iterator(last));
      buf->insert(buf->end(), *last);	

      if(mdebug){
	for(unsigned int a=0; a<buf->size(); ++a)
	  LOG(debug) << "buf[" << a << "]" << std::hex << reinterpret_cast<Data::Bits*>(&(buf->at(a)))->raw;

	LOG(debug) << " last != first  1 :  first = " << std::hex << reinterpret_cast<Data::Bits*>(first)->raw;
	LOG(debug) << " last != first > 1 :  last  = " << std::hex << reinterpret_cast<Data::Bits*>(last)->raw;
      }

    }else if ((last == first) && (hbf_flag ==2)) { // buf[data + first delimiter] + last[second delimiter]
      buf->insert(buf->end(), *last);
    }
    
    auto sbuf  = std::make_unique<decltype(fInputDataloads)>(std::move(fInputDataloads));    
    HBFHeader hbfHeader;
    hbfHeader.length   = sizeof(hbfHeader) + buf->size()*sizeof(uint64_t);
    hbfHeader.hLength  = sizeof(hbfHeader); // byte
    hbfHeader.reserve  = 0;

    const auto whbfHeader = reinterpret_cast<Data::Word*>(&hbfHeader); 
    sbuf->insert(sbuf->end(), *whbfHeader);
    sbuf->insert(sbuf->end(), *(whbfHeader+1));
    sbuf->insert(sbuf->end(), buf->begin(), buf->end());

    if(mdebug){
      for(unsigned int a=0; a<sbuf->size(); ++a)
	LOG(debug) << "sbuf[" << a << "]" << std::hex << reinterpret_cast<Data::Bits*>(&(sbuf->at(a)))->raw;
    }

    NewData();
    if (!buf->empty()) {
      fWorkingPayloads->emplace_back(MessageUtil::NewMessage(*this, std::move(sbuf)));
    }
      
    if (fSplitMethod!=0) {
      if ((fHBFCounter % fMaxHBF == 0) && (fHBFCounter>0)) {
	LOG(debug) << " calling FinalizeSTF() from FillData()";
	FinalizeSTF();
	NewData();
      }
    }
    
}

//______________________________________________________________________________
void MosaixSTFBuilder::FinalizeSTF()
{
    //LOG(debug) << " FinalizeSTF()";
    auto stfHeader          = std::make_unique<STF::Header>();
    if (fTimeFrameIdType==TimeFrameIdType::SequenceNumberOfTimeFrames) {
        stfHeader->timeFrameId = fSTFSequenceNumber;
    } else {
        stfHeader->timeFrameId = fSTFId;
    }
    fSTFId = -1;
    stfHeader->femType      = fFEMType;
    stfHeader->femId        = fFEMId;
    stfHeader->length       = std::accumulate(fWorkingPayloads->begin(), fWorkingPayloads->end(), sizeof(STF::Header),
    [](auto init, auto& m) {
        return (!m) ? init : init + m->GetSize();
    });

    stfHeader->hLength      = sizeof(*stfHeader);
    stfHeader->numMessages  = fWorkingPayloads->size() - 1;

    struct timeval curtime;
    gettimeofday(&curtime, NULL);
    stfHeader->timeSec = curtime.tv_sec;
    stfHeader->timeUSec = curtime.tv_usec;

    stfHeader->type = fThrottlingOut || fThrottlingIn;
    
    fThrottlingOut = 0;
    fThrottlingIn  = 0;
    
    //  std::cout << "femtype:  "<< stfHeader->femType << std::endl;
    //  std::cout << "sec:  "<< stfHeader->timeSec << std::endl;
    //  std::cout << "usec: "<< stfHeader->timeUSec << std::endl;

    // replace first element with STF header
    fWorkingPayloads->at(0) = MessageUtil::NewMessage(*this, std::move(stfHeader));

    fOutputPayloads.emplace(std::move(fWorkingPayloads));

    ++fSTFSequenceNumber;
    fHBFCounter = 0;
    
}


//______________________________________________________________________________
bool MosaixSTFBuilder::HandleData(FairMQMessagePtr& msg, int index)
{
    namespace Data = AmQStrTdc::Data;

    if(mdebug)
        std::cout << "HandleData() HBF " << fHBFCounter << " input message " << msg->GetSize() << std::endl;

    //Reporter::AddInputMessageSize(msg->GetSize());


    //  std::cout << "============ data in ============= "<< std::endl;
    //  auto indata_size = msg->GetSize();
    //  std::for_each(reinterpret_cast<uint64_t*>(msg->GetData()),
    //		reinterpret_cast<uint64_t*>(msg->GetData() + msg->GetSize()),
    //		::HexDump{4});

    try {
        fMxcrReceivedBytes += msg->GetSize();

        fMxcrParser.Append(msg->GetData(), msg->GetSize());

        MxcrParser::Record record;

        while (fMxcrParser.NextRecord(record)) {
            auto type = static_cast<uint8_t>(record.type);

            if (type >= 1 && type <= 4) {
                ++fMxcrRecordCounts[type];
            }

            fMxcrSplitter.Process(record);

            MosaixSTFSplitter::Frame frame;

            while (fMxcrSplitter.NextFrame(frame)) {

                static_assert(sizeof(STF::Header) == 48);

                STF::Header header{};
                header.timeFrameId = frame.id;
                header.femType = fFEMType;
                header.femId = fFEMId;
                header.numMessages = 1;

                if (frame.payload.size() >
                    UINT32_MAX - sizeof(header)) {
                    throw std::runtime_error("STF too large");
                }

                header.length =
                    sizeof(header) + frame.payload.size();

                struct timeval now{};
                gettimeofday(&now, nullptr);
                header.timeSec = now.tv_sec;
                header.timeUSec = now.tv_usec;

                auto headerMsg = NewMessage(sizeof(header));

                std::memcpy(
                    headerMsg->GetData(),
                    &header,
                    sizeof(header));

                auto dataMsg =
                    NewMessage(frame.payload.size());

                std::memcpy(
                    dataMsg->GetData(),
                    frame.payload.data(),
                    frame.payload.size());

                ++fMxcrStfGenerated;
                fMxcrStfGeneratedBytes += header.length;

                if (fNumDestination > 0) {
                    auto parts = std::make_unique<
                        std::vector<FairMQMessagePtr>>();

                    parts->push_back(std::move(headerMsg));
                    parts->push_back(std::move(dataMsg));

                    fOutputPayloads.emplace(std::move(parts));
                }

                if (fMxcrStfGenerated <= 5) {
                    LOG(info) << "Generated STF: "
                              << header.timeFrameId
                              << " bytes: "
                              << header.length;
                }
            }
        }
        LOG(debug) << "MXCR received bytes: " << fMxcrReceivedBytes;
    } catch (const std::exception& e) {
        LOG(error) << "MXCR parser error: " << e.what();
        return false;
    }

    while (fNumDestination > 0 && !fOutputPayloads.empty()) {
        // create a multipart message and move ownership of messages to the multipart message
        FairMQParts parts;
        FairMQParts dqmParts;

        bool dqmSocketExists = fChannels.count(fDQMChannelName);

        if(mdebug)
            std::cout << " send data " << fOutputPayloads.size() << std::endl;

        auto& payload = fOutputPayloads.front();

        for (auto& tmsg : *payload) {

            if (dqmSocketExists) {
                if (tmsg->GetSize()==sizeof(STF::Header)) {

                    FairMQMessagePtr msgCopy(fTransportFactory->CreateMessage());
                    msgCopy->Copy(*tmsg);
                    dqmParts.AddPart(std::move(msgCopy));
                } else {
		  /*
                    auto b = reinterpret_cast<Bits*>(tmsg->GetData());
                    if (b->head == Data::Heartbeat     ||
                            //	      b->head == Data::ErrorRecovery ||
			b->head == Data::Data     ||
			b->head == Data::SpillEnd) {
                        FairMQMessagePtr msgCopy(fTransportFactory->CreateMessage());
                        msgCopy->Copy(*tmsg);
                        dqmParts.AddPart(std::move(msgCopy));
		    }
		  */

		  FairMQMessagePtr msgCopy(fTransportFactory->CreateMessage());
		  msgCopy->Copy(*tmsg);
		  dqmParts.AddPart(std::move(msgCopy));		  
                }
            }

            parts.AddPart(std::move(tmsg));
        }

        fOutputPayloads.pop();

	/*
#if 1	
	{ // for debug-begin
          std::cout << " parts size = " << parts.Size() << std::endl;
          for (int i=0; i<parts.Size(); ++i){
	    const auto& msg = parts.At(i);

	    if (i==0) {
	      auto stfh = reinterpret_cast<STF::Header*>(msg->GetData());
	      LOG(debug) << "STF " << stfh->timeFrameId << " length " << stfh->length << " header " << msg->GetSize() << std::endl;
	      auto msize = msg->GetSize();
	      std::for_each(reinterpret_cast<uint64_t*>(msg->GetData()),
			    reinterpret_cast<uint64_t*>(msg->GetData() + msize),
			    ::HexDump{4});
	    } else {
	      LOG(debug) << " body " << i << " " << msg->GetSize() << " "
			 << std::showbase << std::hex <<  msg->GetSize() << std::noshowbase<< std::dec << std::endl;
	      auto n = msg->GetSize()/sizeof(Data::Word);

	      std::for_each(reinterpret_cast<Data::Word*>(msg->GetData()),
			    reinterpret_cast<Data::Word*>(msg->GetData()) + n,
			    ::HexDump{4});
	    }
	  }

	} // for debug-end
    //	fH_flag = 0;
#endif	
	*/
        // Push multipart message into send queue
        // LOG(debug) << "send multipart message ";

	auto h = reinterpret_cast<STF::Header*>(parts.At(0)->GetData());
	
        if (dqmSocketExists) {
	  if (Send(dqmParts, fDQMChannelName) < 0) {

                // timeout
                if (NewStatePending()) {
                    LOG(info) << "Device is not RUNNING";
                    return false;
                }
                LOG(error) << "Failed to enqueue sub time frame (DQM) : FEM = " << std::hex << h->femId 
			   << std::dec << "  STF = " << h->timeFrameId << std::endl;
            }
	}

        auto direction = (fTimeFrameIdType==TimeFrameIdType::SequenceNumberOfTimeFrames)
                         ? (h->timeFrameId % fNumDestination)
                         : ((h->timeFrameId/fMaxHBF) % fNumDestination);

        unsigned int err_count = 0;
	
        while (Send(parts, fOutputChannelName, direction, 0) < 0) {
            // timeout
            if (NewStatePending()) {
                LOG(info) << "Device is not RUNNING";
                return false;
            }
	    if (err_count < 10)
                LOG(warn) << "Failed to enqueue sub time frame (data) : FEM = " << std::hex << h->femId << std::dec
			   << "  STF = " << h->timeFrameId
			   << " direction = " << direction << std::endl;
	    else if (fDiscardOutput && (err_count == 10)) {
	        LOG(error) << "Failed to enqueue sub time frame after 10 attempts. Discarding data : FEM = "
			   << std::hex << h->femId << std::dec << "  STF = " << h->timeFrameId
			   << " direction = " << direction << std::endl;
		break; // parts will be discarded because the parts is declared within the while loop scope.
	    }
            err_count++;
        }
    }

    return true;
}

//______________________________________________________________________________
void MosaixSTFBuilder::Init()
{
    //Reporter::Instance(fConfig);
}

//______________________________________________________________________________
void MosaixSTFBuilder::InitTask()
{

    using opt = OptionKey;
    /*
    {
      // convert IP address  to 32 bit. e.g. 192.168.10.16 -> FEM id = 0xC0A80A10
      //    fFEMId = 0;

      auto femid = fConfig->GetProperty<std::string>(opt::FEMId.data());
      std::istringstream iss(femid);
      std::string token;
      int i = 3;
      while (std::getline(iss, token, '.')) {
        if (i<0)  break;
        uint32_t v = (std::stoul(token) & 0xff) << (8*i);
        // std::cout << " i = " << i << " token = " << token << " v = " << v << std::endl;
        fFEMId |= v;
        --i;
      }
      LOG(debug) << "FEM ID " << std::hex << fFEMId << std::dec << std::endl;
    }
    */

    fInputChannelName  = fConfig->GetProperty<std::string>(opt::InputChannelName.data());
    fOutputChannelName = fConfig->GetProperty<std::string>(opt::OutputChannelName.data());
    fDQMChannelName    = fConfig->GetProperty<std::string>(opt::DQMChannelName.data());

    fTimeFrameIdType = static_cast<TimeFrameIdType>(std::stoi(fConfig->GetProperty<std::string>(opt::TimeFrameIdType.data())));
    
    //////
    // MOSAIX parser test: FEMInfo handshake disabled.
    fFEMId = std::stoull(fConfig->GetProperty<std::string>(opt::FEMId.data()));
    if (fFEMId > 5) throw std::runtime_error("Invalid MOSAIX plane ID");
    LOG(info) << "MOSAIX FEM ID: " << fFEMId;
    fFEMType = 0;

    auto s_maxHBF = fConfig->GetProperty<std::string>(opt::MaxHBF.data());
    fMaxHBF = std::stoi(s_maxHBF);
    if (fMaxHBF<1) {
        LOG(warn) << "fMaxHBF: non-positive value was specified = " << fMaxHBF;
        fMaxHBF = 1;
    }
    LOG(debug) << "fMaxHBF = " <<fMaxHBF;

    auto s_splitMethod = fConfig->GetProperty<std::string>(opt::SplitMethod.data());
    fSplitMethod = std::stoi(s_splitMethod);


    // MOSAIX STF output channel configuration.
    fNumDestination = fChannels.count(fOutputChannelName) ? GetNumSubChannels(fOutputChannelName) : 0;
    LOG(info) << "MOSAIX output destinations: " << fNumDestination;


    LOG(debug) << " data quality monitoring channels: name = " << fDQMChannelName;
      //	       << " num = " << fChannels.count(fDQMChannelName); 
    
    //    if (fChannels.count(fDQMChannelName)) {
    //        LOG(debug) << " data quality monitoring channels: name = " << fDQMChannelName
    //                   << " num = " << fChannels.at(fDQMChannelName).size();      
    //    }

    auto s_DiscardOutput = fConfig->GetProperty<std::string>(opt::DiscardOutput.data());
    fDiscardOutput = ((s_DiscardOutput == "1") || (s_DiscardOutput == "true") || (s_DiscardOutput == "yes"));
    LOG(debug) << " Discard output option: fDiscardOutput = " << fDiscardOutput;
    
    OnData(fInputChannelName, &MosaixSTFBuilder::HandleData);

    //Reporter::Reset();
}

//______________________________________________________________________________
void MosaixSTFBuilder::NewData()
{
    if (!fWorkingPayloads) {
        fWorkingPayloads = std::make_unique<std::vector<FairMQMessagePtr>>();
        fWorkingPayloads->reserve(fMaxHBF*2+1);
        // add an empty message, which will be replaced with sub-time-frame header later.
        fWorkingPayloads->push_back(nullptr);
    }
}

//______________________________________________________________________________
void MosaixSTFBuilder::PostRun()
{
    LOG(info) << "===== MOSAIX STF Summary =====";
    LOG(info) << "Generated STF: " << fMxcrStfGenerated;
    LOG(info) << "Generated STF bytes: " << fMxcrStfGeneratedBytes;
    LOG(info) << "Pre-trigger DATA: " << fMxcrSplitter.PreTriggerData();
    LOG(info) << "Backward DATA dropped: " << fMxcrSplitter.BackwardData();
    LOG(info) << "Pending DATA: " << fMxcrSplitter.PendingData();
    LOG(info) << "Open STF: " << fMxcrSplitter.OpenFrames();
    LOG(info) << "===== MXCR Run Summary =====";
    LOG(info) << "Received Bytes: " << fMxcrReceivedBytes;
    LOG(info) << "DATA: " << fMxcrRecordCounts[1];
    LOG(info) << "TRIGGER: " << fMxcrRecordCounts[2];
    LOG(info) << "HEARTBEAT: " << fMxcrRecordCounts[3];
    LOG(info) << "READOUT_STATUS: " << fMxcrRecordCounts[4];
    LOG(info) << "Header Parsed: " << fMxcrParser.HasHeader();
    LOG(info) << "Remaining Bytes: " << fMxcrParser.BufferedBytes();
    fInputPayloads.clear();
    fInputDataloads.clear();
    fWorkingPayloads.reset();
    SendBuffer ().swap(fOutputPayloads);

    fThrottlingOut = 0;
    fThrottlingIn  = 0;
    
    fLastHeader = 0;
    hbf_flag = 0;
    
    // MOSAIX parser test: no receive loop after STOP.

    LOG(debug) << __func__ << " done";

}

namespace bpo = boost::program_options;

//______________________________________________________________________________
void MosaixSTFBuilder::PreRun()
{
    fMxcrParser.Reset();
    fMxcrSplitter.Reset();
    fMxcrStfGenerated = 0;
    fMxcrStfGeneratedBytes = 0;
    std::fill_n(fMxcrRecordCounts, 5, 0);
    fMxcrReceivedBytes = 0;
  fHBFCounter = 0;
  hbf_flag = 0;
  fdelimiterFrameId = 0;
  fSTFSequenceNumber = 0;
  fLastHeader = 0;
  fSTFId = -1;
}

//______________________________________________________________________________
void addCustomOptions(bpo::options_description& options)
{
    using opt = MosaixSTFBuilder::OptionKey;
    options.add_options()
    (opt::FEMId.data(),             bpo::value<std::string>()->default_value("0"),                        "FEM ID")
    (opt::InputChannelName.data(),  bpo::value<std::string>()->default_value("in"),   "Name of the input channel")
    (opt::OutputChannelName.data(), bpo::value<std::string>()->default_value("out"),  "Name of the output channel")
    (opt::DQMChannelName.data(),    bpo::value<std::string>()->default_value("dqm"),  "Name of the data quality monitoring")
    (opt::MaxHBF.data(),            bpo::value<std::string>()->default_value("1"),    "maximum number of heartbeat frame in one sub time frame")
    (opt::SplitMethod.data(),       bpo::value<std::string>()->default_value("0"),    "STF split method")
    (opt::TimeFrameIdType.data(),   bpo::value<std::string>()->default_value("0"),    "Time frame ID type: 0 = first HB delimiter, 1 = last HB delimiter, 2 = sequence number of time frames")
    (opt::DiscardOutput.data(),     bpo::value<std::string>()->default_value("false"),"Discard Output Data during conditional run caused by back pressure. true: discard the data, false: not discard the data.")
    ;
}

//______________________________________________________________________________
std::unique_ptr<fair::mq::Device> getDevice(FairMQProgOptions&)
{
    return std::make_unique<MosaixSTFBuilder>();
}
