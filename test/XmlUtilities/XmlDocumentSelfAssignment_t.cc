#include "otsdaq/XmlUtilities/HttpXmlDocument.h"
#include "otsdaq/XmlUtilities/XmlDocument.h"

#include <iostream>

template<typename T>
void assign(T& target, const T& source)
{
	target = source;
}

int main()
{
	ots::XmlDocument document;
	auto*            root = document.getRootElement();
	document.addTextElementToParent("value", "original", root);
	auto* child = root->getFirstChild();
	assign(document, document);
	if(document.getRootElement() != root || root->getFirstChild() != child)
	{
		std::cerr << "XmlDocument self-assignment changed the document\n";
		return 1;
	}

	ots::HttpXmlDocument httpDocument;
	httpDocument.addTextElementToData("value", "original");
	auto* httpRoot = httpDocument.getRootElement();
	auto  children = httpRoot->getChildNodes()->getLength();
	assign(httpDocument, httpDocument);
	if(httpDocument.getRootElement() != httpRoot ||
	   httpRoot->getChildNodes()->getLength() != children)
	{
		std::cerr << "HttpXmlDocument self-assignment changed the document\n";
		return 1;
	}
	return 0;
}
