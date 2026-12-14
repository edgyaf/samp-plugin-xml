#include "SDK/amx/amx.h"
#include "SDK/plugincommon.h"

#include "tinyxpath/tinyxml.h"
#include "tinyxpath/xpath_static.h"

#include <malloc.h>
#include <stdlib.h>
#include <string.h>

typedef void (*logprintf_t)(const char *format, ...);
logprintf_t logprintf;

extern void *pAMXFunctions;

const char *CompletePath(const char path[], const char prefix[]) {
	static char full_path[FILENAME_MAX];

	if (path == NULL)
		path = "";

	while (*path == '.' || *path == '\\' || *path == '/')
		path++;

	// strncat's limit is the number of characters to append, not the buffer
	// size, so compute the space left explicitly to avoid an overflow.
	full_path[0] = '\0';
	strncat(full_path, prefix, FILENAME_MAX - 1);
	strncat(full_path, path, FILENAME_MAX - 1 - strlen(full_path));
	return full_path;
}

namespace {

	// Script handles are raw pointers. A handle of 0 (e.g. a failed lookup)
	// must never be dereferenced.
	inline TiXmlNode *ToNode(cell handle) {
		return (TiXmlNode*)handle;
	}

	inline TiXmlElement *ToElement(cell handle) {
		TiXmlNode *node = ToNode(handle);
		return node != NULL ? node->ToElement() : NULL;
	}

	inline TiXmlDocument *ToDocument(cell handle) {
		TiXmlNode *node = ToNode(handle);
		return node != NULL ? node->ToDocument() : NULL;
	}

	// amx_StrParam yields NULL for an empty string, and TinyXML calls strlen()
	// on whatever it gets, so NULL must be turned into "" before passing it on.
	inline const char *OrEmpty(const char *str) {
		return str != NULL ? str : "";
	}

	// Copies str (NULL counts as "") into a script array of maxlen cells.
	void SetAmxString(AMX *amx, cell param, const char *str, cell maxlen) {
		if (maxlen <= 0)
			return;

		cell *addr = NULL;
		if (amx_GetAddr(amx, param, &addr) != AMX_ERR_NONE || addr == NULL)
			return;

		if (str == NULL) {
			addr[0] = 0;
			return;
		}
		amx_SetString(addr, str, 0, 0, (size_t)maxlen);
	}

} // namespace

namespace natives {

	using namespace TinyXPath;

	// native XMLNode:XML_CreateDocument(const filename[], const version[] = "1.0", const encoding[] = "ISO-8859-1");
	cell AMX_NATIVE_CALL XML_CreateDocument(AMX *amx, cell params[]) {
		char *filename, *version, *encoding;
		amx_StrParam(amx, params[1], filename);
		amx_StrParam(amx, params[2], version);
		amx_StrParam(amx, params[3], encoding);

		TiXmlDocument *doc = new TiXmlDocument(CompletePath(filename, "scriptfiles/"));
		TiXmlDeclaration *decl = new TiXmlDeclaration(OrEmpty(version), OrEmpty(encoding), "");
		doc->LinkEndChild(decl);
		return (cell)doc;
	}

	// native XMLNode:XML_LoadDocument(const filename[]);
	cell AMX_NATIVE_CALL XML_LoadDocument(AMX *amx, cell params[]) {
		char *filename;
		amx_StrParam(amx, params[1], filename);

		if (filename == NULL) {
			logprintf("XML Error: XML_LoadDocument called with an empty filename");
			return 0;
		}

		TiXmlDocument *doc = new TiXmlDocument;
		doc->LoadFile(CompletePath(filename, "scriptfiles/"));

		if (doc->Error()) {
			logprintf("XML Error %d: %s (line: %d, col: %d)",
					doc->ErrorId(), doc->ErrorDesc(), doc->ErrorRow(), doc->ErrorCol());
		}
		return (cell)doc;
	}

	// native bool:XML_SaveDocument(XMLNode:doc, const filename[] = "");
	cell AMX_NATIVE_CALL XML_SaveDocument(AMX *amx, cell params[]) {
		char *filename;
		amx_StrParam(amx, params[2], filename);

		// Casting a non-document node to TiXmlDocument and saving it is
		// undefined behaviour, so only accept real documents.
		TiXmlDocument *doc = ToDocument(params[1]);
		if (doc == NULL)
			return 0;

		if (filename == NULL) {
			return (cell)doc->SaveFile();
		}
		else {
			return (cell)doc->SaveFile(filename);
		}
	}

	// native XML_UnloadDocument(XMLNode:doc);
	cell AMX_NATIVE_CALL XML_UnloadDocument(AMX *amx, cell params[]) {
		// Deleting a node that still has a parent would leave a dangling
		// pointer in that parent, so only delete real (root) documents.
		TiXmlDocument *doc = ToDocument(params[1]);
		if (doc != NULL)
			delete doc;
		return 0;
	}

	// native XMLNode:XML_CreateNode(XMLNode:parent, const value[], e_XML_NODE_TYPE:type = e_XML_NODE_ELEMENT);
	cell AMX_NATIVE_CALL XML_CreateNode(AMX *amx, cell params[]) {
		char *value;
		amx_StrParam(amx, params[2], value);

		TiXmlNode *parent = ToNode(params[1]);
		if (parent == NULL)
			return 0;

		TiXmlNode *child;
		switch (params[3]) {
			case TiXmlNode::ELEMENT:
				child = new TiXmlElement(OrEmpty(value));
				break;
			case TiXmlNode::COMMENT:
				child = new TiXmlComment(OrEmpty(value));
				break;
			case TiXmlNode::TEXT:
				child = new TiXmlText(OrEmpty(value));
				break;
			default:
				child = new TiXmlElement(OrEmpty(value));
				break;
		}
		// LinkEndChild deletes the child and returns NULL if it refuses it.
		return (cell)parent->LinkEndChild(child);
	}

	// native bool:XML_RemoveChild(XMLNode:parent, XMLNode:child);
	cell AMX_NATIVE_CALL XML_RemoveChild(AMX *amx, cell params[]) {
		TiXmlNode *parent = ToNode(params[1]);
		TiXmlNode *child  = ToNode(params[2]);
		if (parent == NULL || child == NULL || child->Parent() != parent)
			return 0;
		return (cell)parent->RemoveChild(child);
	}

	// native XML_DestroyNode(XMLNode:node);
	cell AMX_NATIVE_CALL XML_DestroyNode(AMX *amx, cell params[]) {
		TiXmlNode *node = ToNode(params[1]);
		if (node == NULL)
			return 0;

		// A plain delete would leave the parent pointing at freed memory and
		// crash on the next traversal or save. Unlink it from the parent first
		// (RemoveChild also deletes it).
		TiXmlNode *parent = node->Parent();
		if (parent != NULL)
			parent->RemoveChild(node);
		else
			delete node;
		return 0;
	}

	// native XMLNode:XML_GetFirstChild(XMLNode:node, const value[] = "");
	cell AMX_NATIVE_CALL XML_GetFirstChild(AMX *amx, cell params[]) {
		char *value;
		amx_StrParam(amx, params[2], value);

		TiXmlNode *node = ToNode(params[1]);
		if (node == NULL)
			return 0;

		if (value != NULL) {
			// Find by value
			return (cell)node->FirstChild(value);
		}
		else {
			return (cell)node->FirstChild();
		}
	}

	// native XMLNode:XML_GetLastChild(XMLNode:node, const value[] = "");
	cell AMX_NATIVE_CALL XML_GetLastChild(AMX *amx, cell params[]) {
		char *value;
		amx_StrParam(amx, params[2], value);

		TiXmlNode *node = ToNode(params[1]);
		if (node == NULL)
			return 0;

		if (value != NULL) {
			// Find by value
			return (cell)node->LastChild(value);
		}
		else {
			return (cell)node->LastChild();
		}
	}

	// native XMLNode:XML_GetNextSibling(XMLNode:node, const value[] = "");
	cell AMX_NATIVE_CALL XML_GetNextSibling(AMX *amx, cell params[]) {
		char *value;
		amx_StrParam(amx, params[2], value);

		TiXmlNode *node = ToNode(params[1]);
		if (node == NULL)
			return 0;

		if (value != NULL) {
			return (cell)node->NextSibling(value);
		}
		else {
			return (cell)node->NextSibling();
		}
	}

	// native XMLNode:XML_GetPreviousSibling(XMLNode:node, const value[] = "");
	cell AMX_NATIVE_CALL XML_GetPreviousSibling(AMX *amx, cell params[]) {
		char *value;
		amx_StrParam(amx, params[2], value);

		TiXmlNode *node = ToNode(params[1]);
		if (node == NULL)
			return 0;

		if (value != NULL) {
			return (cell)node->PreviousSibling(value);
		}
		else {
			return (cell)node->PreviousSibling();
		}
	}

	// native XMLNode:XML_GetParent(XMLNode:node);
	cell AMX_NATIVE_CALL XML_GetParent(AMX *amx, cell params[]) {
		TiXmlNode *node = ToNode(params[1]);
		if (node == NULL)
			return 0;
		return (cell)node->Parent();
	}

	// native XML_GetValue(XMLNode:node, value[], maxlen = sizeof(value));
	cell AMX_NATIVE_CALL XML_GetValue(AMX *amx, cell params[]) {
		TiXmlNode *node = ToNode(params[1]);
		SetAmxString(amx, params[2], node != NULL ? node->Value() : NULL, params[3]);
		return 0;
	}

	// native XML_SetValue(XMLNode:node, const value[]);
	cell AMX_NATIVE_CALL XML_SetValue(AMX *amx, cell params[]) {
		char *value;
		amx_StrParam(amx, params[2], value);

		TiXmlNode *node = ToNode(params[1]);
		if (node == NULL)
			return 0;

		if (node->Type() == TiXmlNode::DOCUMENT) {
			node->SetValue(CompletePath(value, "scriptfiles/"));
		}
		else {
			node->SetValue(OrEmpty(value));
		}
		return 0;
	}

	// native bool:XML_GetAttribute(XMLNode:element, const name[], value[], maxlen = sizeof(value));
	cell AMX_NATIVE_CALL XML_GetAttribute(AMX *amx, cell params[]) {
		char *name;
		amx_StrParam(amx, params[2], name);

		// The node may be 0, may not be an element (text, comment, document),
		// the name may be empty, or the attribute may simply not exist.
		const char *value = NULL;
		TiXmlElement *element = ToElement(params[1]);
		if (element != NULL && name != NULL)
			value = element->Attribute(name);

		SetAmxString(amx, params[3], value, params[4]);
		return value != NULL;
	}

	// native XML_SetAttribute(XMLNode:element, const name[], const value[]);
	cell AMX_NATIVE_CALL XML_SetAttribute(AMX *amx, cell params[]) {
		char *name, *value;
		amx_StrParam(amx, params[2], name);
		amx_StrParam(amx, params[3], value);

		TiXmlElement *element = ToElement(params[1]);
		if (element == NULL || name == NULL)
			return 0;

		element->SetAttribute(name, OrEmpty(value));
		return 0;
	}

	// native XML_RemoveAttribute(XMLNode:element, const name[]);
	cell AMX_NATIVE_CALL XML_RemoveAttribute(AMX *amx, cell params[]) {
		char *name;
		amx_StrParam(amx, params[2], name);

		TiXmlElement *element = ToElement(params[1]);
		if (element == NULL || name == NULL)
			return 0;

		element->RemoveAttribute(name);
		return 0;
	}

	// native e_XML_NODE_TYPE:XML_GetNodeType(XMLNode:node);
	cell AMX_NATIVE_CALL XML_GetNodeType(AMX *amx, cell params[]) {
		TiXmlNode *node = ToNode(params[1]);
		if (node == NULL)
			return -1;
		return (cell)node->Type();
	}

	// The XPath functions below also catch any exception, since letting one
	// escape into the server would terminate it.

	// native XML_GetXPathInt(XMLNode:root, const xpath[]);
	cell AMX_NATIVE_CALL XML_GetXPathInt(AMX *amx, cell params[]) {
		char *xpath;
		amx_StrParam(amx, params[2], xpath);

		TiXmlNode *root = ToNode(params[1]);
		if (root == NULL || xpath == NULL)
			return 0;

		try {
			return (cell)i_xpath_int(root, xpath);
		}
		catch (...) {
			return 0;
		}
	}

	// native bool:XML_GetXPathBool(XMLNode:root, const xpath[]);
	cell AMX_NATIVE_CALL XML_GetXPathBool(AMX *amx, cell params[]) {
		char *xpath;
		amx_StrParam(amx, params[2], xpath);

		TiXmlNode *root = ToNode(params[1]);
		if (root == NULL || xpath == NULL)
			return 0;

		try {
			return (cell)o_xpath_bool(root, xpath);
		}
		catch (...) {
			return 0;
		}
	}

	// native Float:XML_GetXPathFloat(XMLNode:root, const xpath[]);
	cell AMX_NATIVE_CALL XML_GetXPathFloat(AMX *amx, cell params[]) {
		char *xpath;
		amx_StrParam(amx, params[2], xpath);

		float result = 0.0f;
		TiXmlNode *root = ToNode(params[1]);
		if (root != NULL && xpath != NULL) {
			try {
				result = (float)d_xpath_double(root, xpath);
			}
			catch (...) {
				result = 0.0f;
			}
		}
		return amx_ftoc(result);
	}

	// native XML_GetXPathString(XMLNode:root, const xpath[], result[], maxlen = sizeof(result));
	cell AMX_NATIVE_CALL XML_GetXPathString(AMX *amx, cell params[]) {
		char *xpath;
		amx_StrParam(amx, params[2], xpath);

		TiXmlNode *root = ToNode(params[1]);
		if (root == NULL || xpath == NULL) {
			SetAmxString(amx, params[3], NULL, params[4]);
			return 0;
		}

		try {
			// Keep the string alive while it is copied: taking c_str() of the
			// temporary returned by S_xpath_string left a dangling pointer.
			TIXML_STRING result = S_xpath_string(root, xpath);
			SetAmxString(amx, params[3], result.c_str(), params[4]);
		}
		catch (...) {
			SetAmxString(amx, params[3], NULL, params[4]);
		}
		return 0;
	}

	// native XMLNode:XML_GetXPathNode(XMLNode:root, const xpath[]);
	cell AMX_NATIVE_CALL XML_GetXPathNode(AMX *amx, cell params[]) {
		char *xpath;
		amx_StrParam(amx, params[2], xpath);

		TiXmlNode *root = ToNode(params[1]);
		if (root == NULL || xpath == NULL)
			return 0;

		try {
			return (cell)XNp_xpath_node(root, xpath);
		}
		catch (...) {
			return 0;
		}
	}

	static const AMX_NATIVE_INFO all[] = {
		// tree
		{"XML_CreateDocument",     XML_CreateDocument},
		{"XML_LoadDocument",       XML_LoadDocument},
		{"XML_SaveDocument",       XML_SaveDocument},
		{"XML_UnloadDocument",     XML_UnloadDocument},
		{"XML_CreateNode",         XML_CreateNode},
		{"XML_RemoveChild",        XML_RemoveChild},
		{"XML_DestroyNode",        XML_DestroyNode},
		{"XML_GetFirstChild",      XML_GetFirstChild},
		{"XML_GetLastChild",       XML_GetLastChild},
		{"XML_GetNextSibling",     XML_GetNextSibling},
		{"XML_GetPreviousSibling", XML_GetPreviousSibling},
		{"XML_GetParent",          XML_GetParent},
		{"XML_GetValue",           XML_GetValue},
		{"XML_SetValue",           XML_SetValue},
		{"XML_GetAttribute",       XML_GetAttribute},
		{"XML_SetAttribute",       XML_SetAttribute},
		{"XML_RemoveAttribute",    XML_RemoveAttribute},
		{"XML_GetNodeType",        XML_GetNodeType},
		// xpath
		{"XML_GetXPathInt",        XML_GetXPathInt},
		{"XML_GetXPathBool",       XML_GetXPathBool},
		{"XML_GetXPathFloat",      XML_GetXPathFloat},
		{"XML_GetXPathString",     XML_GetXPathString},
		{"XML_GetXPathNode",       XML_GetXPathNode},
		{NULL,                     NULL}
	};

} // namespace natives

PLUGIN_EXPORT unsigned int PLUGIN_CALL Supports() {
	return SUPPORTS_VERSION | SUPPORTS_AMX_NATIVES;
}

PLUGIN_EXPORT bool PLUGIN_CALL Load(void **ppData) {
	pAMXFunctions = ppData[PLUGIN_DATA_AMX_EXPORTS];
	logprintf = (logprintf_t)ppData[PLUGIN_DATA_LOGPRINTF];
	logprintf("  XML plugin 1.0");
	return true;
}

PLUGIN_EXPORT void PLUGIN_CALL Unload() {
	return;
}

PLUGIN_EXPORT int PLUGIN_CALL AmxLoad(AMX *amx) {
	return amx_Register(amx, natives::all, -1);
}

PLUGIN_EXPORT int PLUGIN_CALL AmxUnload(AMX *amx)
{
	return AMX_ERR_NONE;
}



