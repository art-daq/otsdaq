if(DEFINED ENV{OTS_LITE})
	set(OTS_ARTDAQ_CORE_UTILITIES otsdaq::XdaqLite)
else()
	set(OTS_ARTDAQ_CORE_UTILITIES artdaq-core::Utilities)
endif()

cet_make_library(LIBRARY_NAME MessageFacility
	SOURCE MessageFacility.cc OtsKafkaPublisher.cc TRACEController.cc
  LIBRARIES PUBLIC
  otsdaq::Macros
  ${OTS_ARTDAQ_CORE_UTILITIES}
  )

# Optional publishing of ots events to Kafka (see OtsKafkaPublisher.h), enabled if librdkafka is found
#	Note: the header location can be given by environment variable RDKAFKA_ROOT
find_path(RDKAFKA_INCLUDE_DIR librdkafka/rdkafka.h
		 HINTS ENV RDKAFKA_ROOT PATH_SUFFIXES include)
find_library(RDKAFKA_LIBRARY NAMES rdkafka librdkafka.so.1
		 HINTS ENV RDKAFKA_ROOT PATH_SUFFIXES lib lib64)
if(RDKAFKA_INCLUDE_DIR AND RDKAFKA_LIBRARY)
	message(STATUS "otsdaq MessageFacility: Kafka publishing enabled with ${RDKAFKA_LIBRARY}")
	target_include_directories(MessageFacility SYSTEM PRIVATE ${RDKAFKA_INCLUDE_DIR})
	target_link_libraries(MessageFacility PRIVATE ${RDKAFKA_LIBRARY})
	target_compile_definitions(MessageFacility PRIVATE OTS_HAVE_RDKAFKA)
else()
	message(STATUS "otsdaq MessageFacility: Kafka publishing disabled, librdkafka not found")
endif()

install_headers()
install_source()
