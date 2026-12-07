#include <zeroslack/semantic/semanticworkspacecache.h>
#include "fsmprocedure.h"
#include "semanticindexsnapshot.h"
#include "semanticrelationshiprows.h"
#include <zeroslack/text/pathcase.h>
#include <slang/util/VersionInfo.h>
#include <QBuffer>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QStandardPaths>
#include <QtEndian>
#include <zlib.h>
#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace {
constexpr quint32 protocol = 5;
constexpr qint64 maximumPayload = 256 * 1024 * 1024;
constexpr qint64 maximumDecoded = 512 * 1024 * 1024;
constexpr qint64 maximumInputBytes = 128 * 1024 * 1024;
constexpr quint32 maximumItems = 2'000'000;
const QByteArray magic("ZSSEM001",8);

struct InvalidCache : std::runtime_error {
    explicit InvalidCache(const char* reason="Invalid semantic cache") : std::runtime_error(reason) {}
};

// Every allocation is checked against both the remaining input and a shared
// budget. Qt's unbounded container/string extraction is deliberately avoided.
class Codec {
public:
    Codec(QByteArray& bytes, bool reading, std::function<bool()> cancelled = {}, bool packed = false,
          qint64 allocationBudget = maximumDecoded)
        : buffer(&bytes), reading(reading), cancelled(std::move(cancelled)), packed(packed), bytes(bytes),
          budget(allocationBudget) {
        buffer.open(reading ? QIODevice::ReadOnly : QIODevice::WriteOnly);
        stream.setDevice(&buffer); stream.setVersion(QDataStream::Qt_6_0);
        stream.setByteOrder(QDataStream::LittleEndian);
    }
    template<class... T> void operator()(T&... values) { (value(values), ...); }
    template<class... T> void nested(T&... values) {
        if (depth >= 128) throw InvalidCache("Semantic cache nesting limit exceeded");
        QScopedValueRollback<int> restoreDepth(depth, depth + 1);
        (*this)(values...);
    }
    bool atEnd() const { return packed ? cursor == bytes.size() : buffer.atEnd(); }
    qint64 remainingBudget() const { return budget; }
    void check(qint64 allocation = 0) {
        if (allocation<0 || allocation>budget) throw InvalidCache("Decoded semantic cache block exceeds allocation limit");
        if (packed) {
            const auto position = reading ? cursor : bytes.size();
            if (position >= nextCheck) {
                if (position > maximumPayload || (cancelled && cancelled())) throw InvalidCache();
                nextCheck = position + 16384;
            }
        } else if ((cancelled && cancelled()) || stream.status()!=QDataStream::Ok
                   || buffer.pos()>maximumPayload) throw InvalidCache();
        budget -= allocation;
    }
    template<class T> void value(T& item) {
        check();
        if constexpr (std::is_enum_v<T>) {
            qint32 encoded = qint32(item); scalar(encoded);
            if(encoded<0 || encoded>4096) throw InvalidCache();
            if (reading) item=static_cast<T>(encoded);
        } else if constexpr (std::is_same_v<T,bool>) {
            quint8 encoded=item ? 1 : 0; scalar(encoded);
            if (encoded>1) throw InvalidCache();
            if (reading) item=encoded!=0;
        } else if constexpr (std::is_integral_v<T>) {
            using Wire = std::conditional_t<sizeof(T)<=4,
                std::conditional_t<std::is_signed_v<T>,qint32,quint32>,
                std::conditional_t<std::is_signed_v<T>,qint64,quint64>>;
            Wire encoded=Wire(item); scalar(encoded); if(reading) item=T(encoded);
        } else visit(*this,item);
    }
    void value(QString& text) {
        if (packed) {
            quint32 code = 0;
            if (!reading) {
                if (!text.isNull()) {
                    if (text.isEmpty()) code = 1;
                    else {
                        const auto found = stringIds.constFind(text);
                        if (found != stringIds.cend()) code = found.value();
                        else {
                            if (stringIds.size() >= maximumItems) throw InvalidCache();
                            code = 2;
                            stringIds.insert(text, quint32(stringIds.size()) + 3);
                        }
                    }
                }
            }
            scalar(code);
            if (code != 2) {
                if (reading) {
                    if (code > 2 && code - 3 >= strings.size()) throw InvalidCache();
                    text = code == 0 ? QString() : code == 1 ? QStringLiteral("") : strings.at(code - 3);
                }
                return;
            }
        }
        quint32 size=text.isNull() ? 0xffffffffu : quint32(text.size()*2);
        scalar(size);
        if(size==0xffffffffu) {
            if(packed) throw InvalidCache();
            if(reading) text=QString();
            return;
        }
        if(size%2 || size>maximumPayload) throw InvalidCache();
        if(reading) {
            requireBytes(size); check(size); text=QString(size/2,Qt::Uninitialized);
            raw(reinterpret_cast<char*>(text.data()),size);
#if Q_BYTE_ORDER == Q_BIG_ENDIAN
            qFromLittleEndian<quint16>(text.constData(),size/2,text.data());
#endif
        } else {
            if(packed) check(qint64(size)+sizeof(QString));
#if Q_BYTE_ORDER == Q_BIG_ENDIAN
            QString little=text; qToLittleEndian<quint16>(text.constData(),size/2,little.data());
            raw(reinterpret_cast<const char*>(little.constData()),size);
#else
            raw(reinterpret_cast<const char*>(text.constData()),size);
#endif
        }
        if (packed && reading) {
            if (text.isEmpty() || strings.size() >= maximumItems) throw InvalidCache();
            check(sizeof(QString)); strings.append(text);
        }
        check();
    }
    void value(QByteArray& bytes) {
        quint32 size=bytes.isNull()?0xffffffffu:quint32(bytes.size()); scalar(size);
        if(size==0xffffffffu) { if(reading) bytes=QByteArray(); return; }
        if(size>maximumPayload) throw InvalidCache();
        if(reading) { requireBytes(size); check(size); bytes.resize(size);
            raw(bytes.data(),size); }
        else { if(packed) check(size); raw(bytes.constData(),size); }
        check();
    }
    template<class T> void value(QList<T>& items) {
        const auto count=size(items.size(),sizeof(T));
        if(reading) { items.clear(); items.reserve(count);
            for(quint32 i=0;i<count;++i) { T item{}; value(item); items.append(std::move(item)); } }
        else for(auto it=items.cbegin();it!=items.cend();++it) value(const_cast<T&>(*it));
    }
    void value(QStringList& items) { value<QString>(static_cast<QList<QString>&>(items)); }
    template<class T> void value(QSet<T>& items) {
        const auto count=size(items.size(),sizeof(T)+48);
        if(reading) { items.clear(); for(quint32 i=0;i<count;++i) { T item{}; value(item);
            if(items.contains(item)) throw InvalidCache(); items.insert(std::move(item)); } }
        else { auto sorted=items.values(); std::sort(sorted.begin(),sorted.end());
            for(auto& item:sorted) value(item); }
    }
    template<class K,class V> void value(QHash<K,V>& items) { map(items); }
    template<class K,class V> void value(QMap<K,V>& items) { map(items); }
    template<class T> void value(std::shared_ptr<const T>& item) {
        bool present=bool(item); value(present);
        if(reading) { if(!present) item.reset(); else { check(sizeof(T)); auto decoded=std::make_shared<T>();
            value(*decoded); item=std::move(decoded); } }
        else if(present) { if(packed) check(sizeof(T)); value(const_cast<T&>(*item)); }
    }
private:
    QBuffer buffer;
    QDataStream stream;
    bool reading;
    std::function<bool()> cancelled;
    bool packed;
    QByteArray& bytes;
    qsizetype cursor=0, nextCheck=0;
    QHash<QString,quint32> stringIds;
    QList<QString> strings;
    qint64 budget;
    int depth = 0;
    void requireBytes(qint64 count) {
        if(count>(packed ? bytes.size()-cursor : buffer.bytesAvailable())) throw InvalidCache();
    }
    void raw(char* data, quint32 size) {
        if (!packed) {
            if (stream.readRawData(data,size)!=size) throw InvalidCache();
        } else {
            requireBytes(size); std::memcpy(data,bytes.constData()+cursor,size); cursor+=size;
        }
    }
    void raw(const char* data, quint32 size) {
        if (!packed) stream.writeRawData(data,size);
        else {
            if (size>maximumPayload-bytes.size()) throw InvalidCache();
            bytes.append(data,size);
        }
    }
    template<class T> void scalar(T& item) {
        if (packed) {
            using U = std::make_unsigned_t<T>;
            if (reading) {
                U value = 0;
                for (unsigned shift = 0;; shift += 7) {
                    requireBytes(1);
                    const quint8 byte = quint8(bytes.constData()[cursor++]);
                    if (shift >= sizeof(T)*8 || U(byte & 127) > (std::numeric_limits<U>::max() >> shift))
                        throw InvalidCache();
                    value |= U(byte & 127) << shift;
                    if (!(byte & 128)) break;
                }
                if constexpr (std::is_signed_v<T>) item = T((value >> 1) ^ (U(0) - (value & 1)));
                else item = T(value);
            } else {
                U value = U(item);
                if constexpr (std::is_signed_v<T>) value = (value << 1) ^ (U(0) - U(item < 0));
                char encoded[(sizeof(T)*8+6)/7]; int length=0;
                while (value >= 128) { encoded[length++]=char((value & 127) | 128); value >>= 7; }
                encoded[length++]=char(value); bytes.append(encoded,length);
            }
        } else if(reading) { requireBytes(sizeof(T)); stream>>item; } else stream<<item;
        check();
    }
    quint32 size(qsizetype current, qsizetype cost) {
        if(current>maximumItems) throw InvalidCache();
        quint32 count=quint32(current); scalar(count);
        if(count>maximumItems) throw InvalidCache();
        if(reading) requireBytes(count);
        if(reading || packed) check(qint64(count)*cost);
        return count;
    }
    template<class Map> void map(Map& items) {
        using K=typename Map::key_type; using V=typename Map::mapped_type;
        const auto count=size(items.size(),sizeof(K)+sizeof(V)+64);
        if(reading) { items.clear(); for(quint32 i=0;i<count;++i) { K key{}; V item{}; value(key); value(item);
            if(items.contains(key)) throw InvalidCache(); items.insert(std::move(key),std::move(item)); } }
        else { auto keys=items.keys(); std::sort(keys.begin(),keys.end());
            for(auto& key:keys) { value(key); value(const_cast<V&>(items.constFind(key).value())); } }
    }
};

// Structured bindings make an added aggregate field a compilation failure until
// the persistent value schema is reviewed. Handles are rebound, never persisted.
#define FIELDS(Type, ...) void visit(Codec& c, Type& item) { auto& [__VA_ARGS__]=item; c(__VA_ARGS__); }
FIELDS(SymbolStableKey,fileName,symbolName,declarationKind,ownerScope,sourcePosition,sourceLength)
FIELDS(SemanticSymbolLocation,fileName,startLine,startColumn,endLine,endColumn,position,length)
FIELDS(SemanticSymbolOwner,kind,name,stableKey,interfaceLike)
FIELDS(SemanticSymbolTypeReference,rawTypeText,resolvedTypeName,resolvedTypeKind,modportName,stableKey)
FIELDS(SemanticStructuredSelectorFact,kind,name,sourceIndex,storageIndex)
FIELDS(SemanticStructuredEnumValueFact,name,expressionText,valueText,displayValueText,available,expressionFailureReason,hierarchicalExpressionText,unqualifiedReferenceAvailable)
FIELDS(SemanticStructuredLeafFact,relativePath,selectors,direction,canonicalTypeId,resolvedTypeText,fixedSize,integral,signedIntegral,bitWidth,packedBitOffsetValid,packedBitOffset,enumValues)
FIELDS(SemanticSignalRoleEvidence,role,edge,activeLevel,rule,sourceSignal,sourceInstance,sourceFile,sourceLine,mappingChain,parameters,analysisIdentity,sourceHashes)
FIELDS(SemanticElaboratedSymbolInfo,available,portDirection,readable,writable,packedRank,unpackedRank,fixedSize,integral,unpackedArray,interfaceType,signedIntegral,bitWidth,enumValues,driverPresence,driverCount,continuousDriverCount,proceduralDriverCount,portConnectionDriverCount,signalRoles,signalRoleIssues,signalRoleConflict,sourceTextDisplaysEffectiveValue,valueText,displayValueText,expressionText,valueSourceText,resolvedTypeText,packedDimensionsText,unpackedDimensionsText,unpackedElementCountText,bitWidthText,signednessText,interfaceName,modportName,structuredLeavesAvailable,structuredLeaves,structuredFailureReason,failureReason)
FIELDS(SemanticConstantEvaluationNode,id,operationName,expressionText,operandIds,parameterDependencyIds,resultValueText,evaluated,evidenceId)
FIELDS(SemanticParameterDependencyNode,identity,name,localparam,rootEvaluationNodeId,dependencyIds,valueText,evaluated,evidenceId)
FIELDS(SemanticConstantDependencyGraph,evaluationNodes,parameters,complete,evidenceId,failureReason)
FIELDS(SemanticTypeDimensionFact,kind,canonicalId,declarationText,leftEvaluationNodeId,rightEvaluationNodeId,elementCountText,emitInDeclaration,complete,evidenceId)
FIELDS(SemanticTypedefResolutionStep,sourceTypeId,sourceTypeName,targetTypeId,declarationIdentity,introducedDimensionIds,evidenceId)
FIELDS(SemanticDeclaredTypeFacts,externalDeclarationBaseText,rootTypeId,canonicalTypeId,declarationShapeId,declarationBaseText,signednessKnown,signedIntegral,complete,dimensions,typedefChain,constants,evidenceId,failureReason)
FIELDS(SemanticCallableArgument,name,hasDefault,typeText,input)
FIELDS(SemanticSymbolPresentation,callableSignatureAvailable,callableArguments,callableQualifiedName,callableReturnType,callableReturnsVoid,directModuleVariable,declarationText,expressionText,enumTypeName,enumUnderlyingBitWidthText,packedDimensionsText,unpackedDimensionsText,effectiveScopeKind,qualifiedScopePath,computationRevision,documentRevision,defaultInfo,instanceInfoByPath,objectInfoByPath,elaboratedInstancePaths,defaultDeclaredTypeFacts,declaredTypeFactsByPath)
FIELDS(SemanticAnalysisBandMetadata,label,displayName,priority,publicationCheckpoint)
void visit(Codec& c, QPair<int,QString>& key) { c(key.first, key.second); }
void visit(Codec& c, FsmProcedure::Guard& guard) {
    auto& [expression,positive,selector,values,caseItem,unresolved,alternative,operands,comparison,logicalNot] = guard;
    c.nested(expression,positive,selector,values,caseItem,unresolved,alternative,operands,comparison,logicalNot);
}
FIELDS(FsmProcedure::Write,target,value,guards,process,source,clocked)
FIELDS(FsmProcedure::Model,writes,resetLevels,requiresElaboration,excludedProcesses,instanceConfigurations)
void visit(Codec& c,SemanticSymbolRecord& item) {
    auto& [stableKey,localHandle,name,location,declarationKind,usageRole,visibility,sourceRole,collectorKind,owner,type,presentation,analysisBand,compilationUnitFileName,compilationUnitSourceOrder,compilationUnitSourceOffset,fsmProcedure]=item;
    Q_UNUSED(localHandle)
    c(stableKey,name,location,declarationKind,usageRole,visibility,sourceRole,collectorKind,owner,type,presentation,analysisBand,compilationUnitFileName,compilationUnitSourceOrder,compilationUnitSourceOffset,fsmProcedure);
}
FIELDS(SemanticSourceRange,fileName,line,column,endLine,endColumn,position,length)
FIELDS(SignalBitRange,known,low,high)
FIELDS(SemanticSignalDependency,kind,boundary,fromInstance,toInstance,fromObject,toObject,fromBits,toBits,processId,processKind,boundaryEvidence,limitations,complete,referenceRole,sourceTrail,bitwiseForward)
void visit(Codec& c,SemanticRelationship& item) {
    auto& [fromId,toId,type,fromStableKey,toStableKey,fromAccessPath,toAccessPath,provenance,confidence,evidenceText,evidenceRange,exactValueForward,signalDependency]=item;
    Q_UNUSED(fromId) Q_UNUSED(toId)
    c(type,fromStableKey,toStableKey,fromAccessPath,toAccessPath,provenance,confidence,evidenceText,evidenceRange,exactValueForward,signalDependency);
}
FIELDS(SemanticDiagnostic,fileName,line,column,message,codeName,ranges,severity,owner,computationRevision,documentRevision)
FIELDS(EffectiveValueFact,kind,status,fileName,startPosition,endPosition,line,expressionText,valueText,resolvedTypeText,packedDimensionsText,unpackedDimensionsText,unpackedElementCountText,bitWidthText,signednessText,instancePath,anchorInstancePath,effectiveScopeKind,qualifiedScopePath,scopePath,provenance,failureReason,stableSourceIdentity,sourceTextDisplaysEffectiveValue,defaultEvaluation,computationRevision,documentRevision)
FIELDS(SemanticCapturedSource,text,readable,overridden,rawSha256)
FIELDS(SemanticAnalysisInput,projectIdentity,generation,sources,documentRevisions,watchFiles,watchDirectories)
FIELDS(ProjectSnapshot,revision,workspaceRoot,allFiles,systemVerilogFiles,includeDirs,defines,fileExtensions,sourceRoles,topModule,activeDesignProjectId,activeDesignTopModule,activeDesignTopFile,explicitDesignSelection,ignoredPaths,sourceDiscoveryComplete)
FIELDS(SemanticAnalysisRuntimePolicy,enabled,planningMode,maxDiagnostics)
FIELDS(SemanticModuleAssociationFact,name,position)
FIELDS(SemanticModuleInstantiationFact,ownerName,targetName,instanceName,constructKind,parameterAssociations,portAssociations,sourceLine,sourceColumn,syntaxComplete,failureReason)
FIELDS(SemanticFileDependencyFacts,fileName,includeNames,moduleDeclarations,packageDeclarations,macroDefinitions,apiDeclarations,instantiatedModules,moduleInstantiations,importedPackages,macroUses,symbolReferences,parseError)
#undef FIELDS

// A block has its own string table and allocation budget. The entire archive
// additionally retains the original disk and uncompressed byte ceilings.
class Blocks {
public:
    Blocks(QByteArray& payload, const std::function<bool()>& cancelled)
        : payload(payload), cancelled(cancelled) {}
    template<class F> void write(qint64& budget,F encode) {
        QByteArray bytes;
        Codec codec(bytes,false,cancelled,true,budget); encode(codec);
        budget=codec.remainingBudget();
        account(bytes.size());
        const auto compressed=qCompress(bytes,1);
        if(compressed.isEmpty() || compressed.size()+4>maximumPayload-payload.size())
            throw InvalidCache("Semantic cache exceeds the on-disk size limit");
        char size[4]; qToLittleEndian(quint32(compressed.size()),size);
        payload.append(size,4); payload.append(compressed);
    }
    template<class F> void read(qint64& budget,F decode) {
        if(payload.size()-cursor<8) throw InvalidCache();
        const auto size=qFromLittleEndian<quint32>(payload.constData()+cursor);
        cursor+=4;
        if(size<4 || size>payload.size()-cursor) throw InvalidCache();
        const auto rawSize=qFromBigEndian<quint32>(payload.constData()+cursor);
        account(rawSize);
        // qUncompress treats its size prefix as a hint and may grow past it.
        // Give zlib a fixed destination, and require it to consume exactly this block.
        QByteArray bytes(rawSize,Qt::Uninitialized);
        uLongf written=rawSize;
        uLong consumed=size-4;
        const auto status=uncompress2(reinterpret_cast<Bytef*>(bytes.data()),&written,
            reinterpret_cast<const Bytef*>(payload.constData()+cursor+4),&consumed);
        if(status!=Z_OK || written!=rawSize || consumed!=size-4) throw InvalidCache();
        cursor+=size;
        Codec codec(bytes,true,cancelled,true,budget); decode(codec);
        if(!codec.atEnd()) throw InvalidCache();
        budget=codec.remainingBudget();
    }
    bool atEnd() const { return cursor==payload.size(); }
private:
    void account(qsizetype size) {
        if((cancelled && cancelled()) || size<=0 || size>maximumPayload || size>maximumDecoded-total)
            throw InvalidCache("Semantic cache exceeds the uncompressed size limit or was cancelled");
        total+=size;
    }
    QByteArray& payload;
    const std::function<bool()>& cancelled;
    qsizetype cursor=0, total=0;
};

struct Layout {
    int recordCount=0;
    QList<int> factCounts, edgeCounts;
    QStringList owners;
    void validate(const QStringList& files) const {
        const auto validCounts=[](const QList<int>& counts) {
            qint64 total=0;
            for(int count:counts) if(count<0 || (total+=count)>maximumItems) return false;
            return true;
        };
        if(recordCount<0 || recordCount>maximumItems || qint64(recordCount)*sizeof(SemanticSymbolRecord)>maximumDecoded
            || factCounts.size()!=files.size() || edgeCounts.size()!=owners.size()
            || QSet<QString>(files.cbegin(),files.cend()).size()!=files.size()
            || QSet<QString>(owners.cbegin(),owners.cend()).size()!=owners.size()
            || !validCounts(factCounts) || !validCounts(edgeCounts)) throw InvalidCache();
        // Bound the expanded compatibility view across all owners, even when
        // the wire representation stores fewer templates.
        qint64 edgeBytes=0;
        for(int count:edgeCounts) edgeBytes+=qint64(count)*sizeof(SemanticRelationship);
        if(edgeBytes>maximumDecoded) throw InvalidCache("Semantic relationship rows exceed allocation limit");
    }
};
template<class F> void batches(int count,int step,F run) {
    for(int first=0;first<count;first+=step) run(first,qMin(count,first+step));
}
void edgeFields(Codec& c,SemanticRelationship& edge) {
    auto& [from,to,type,fromKey,toKey,fromPath,toPath,provenance,confidence,evidence,range,exact,dependency]=edge;
    c(type,fromPath,toPath,provenance,confidence,evidence,range,exact,dependency);
}

QString generator()
{
    QString identity = QStringLiteral("zeroslack-semantic/") + QStringLiteral(ZEROSLACK_SEMANTIC_GENERATOR_VERSION)
        + QStringLiteral("/slang-%1.%2.%3/").arg(slang::VersionInfo::getMajor()).arg(slang::VersionInfo::getMinor()).arg(slang::VersionInfo::getPatch())
        + QString::fromUtf8(slang::VersionInfo::getHash().data(),slang::VersionInfo::getHash().size())
        + QStringLiteral("/source-anchors-v2/fsm-procedures-v2");
#ifdef Q_OS_WIN
    // Legacy captures could omit a case-only include entirely, leaving no
    // fingerprint that would allow it to be distinguished during restore.
    identity += QStringLiteral("/win-directory-case-v1");
#endif
    return identity;
}
QByteArray sha(const QByteArray& bytes) { return QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex(); }
QString normalized(const QString& path) { return SemanticInputCapture::pathKey(path); }

QByteArray configuration(const ProjectSnapshot& project, const SemanticAnalysisRuntimePolicy& policy,
    const QHash<QString, SemanticAnalysisBandMetadata>& bands)
{
    QByteArray bytes; Codec codec(bytes,false);
    auto identity=project.semanticIdentity(); auto roles=project.sourceRoles;
    auto normalizedPolicy=policy.normalized(); auto valueBands=bands;
    codec(identity,roles,normalizedPolicy,valueBands);
    return sha(bytes);
}

bool cleanInputs(const SemanticAnalysisRequest& request, const SemanticAnalysisInput& saved,
                 SemanticInputCapture& disk, const std::function<bool()>& cancelled)
{
    if(!request.project.sourceDiscoveryComplete || saved.projectIdentity!=request.project.semanticIdentity()) return false;
    QStringList paths=saved.sources.keys(); paths.append(request.project.systemVerilogFiles);
    paths.removeDuplicates();
    qint64 inputBytes=0;
    for(const auto& path:paths) {
        inputBytes += qMax(qint64(0),QFileInfo(path).size());
        if((cancelled && cancelled()) || inputBytes>maximumInputBytes
            || SemanticWorkspaceCache::ownsPath(request.project.workspaceRoot,path)) return false;
    }
    if(!disk.capture(paths,cancelled)) return false;
    for(auto it=saved.sources.cbegin();it!=saved.sources.cend();++it) {
        const auto& current=disk.source(it.key());
        if(current.readable!=it->readable || current.text!=it->text) return false;
        if(!it->overridden && current.rawSha256!=it->rawSha256) return false;
    }
    for(auto it=request.sourceOverrides.cbegin();it!=request.sourceOverrides.cend();++it) {
        const auto& source=disk.source(it.key());
        if(!source.readable || source.text!=it.value()) return false;
    }
    for(const auto& source:request.project.systemVerilogFiles)
        if(!disk.source(source).readable) return false;
    return true;
}

QByteArray readPayload(const QString& path, QByteArray& savedConfiguration, int& version)
{
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly) || file.size()<12 || file.size()>maximumPayload+16396) throw InvalidCache();
    if(file.read(8)!=magic) throw InvalidCache();
    QDataStream stream(&file); stream.setByteOrder(QDataStream::LittleEndian);
    quint32 headerSize=0; stream>>headerSize;
    if(headerSize>16384 || headerSize>file.bytesAvailable()) throw InvalidCache();
    const auto manifest=QJsonDocument::fromJson(file.read(headerSize)).object();
    version=manifest.value("protocol").toInt();
    savedConfiguration = manifest.value("configuration").toString().toLatin1();
    if((version<1 || version>int(protocol)) || manifest.value("generator").toString()!=generator()
        || !manifest.value("complete").toBool() || savedConfiguration.size()!=64
        || manifest.value("payloadBytes").toInteger()!=file.bytesAvailable()) throw InvalidCache();
    auto bytes=file.readAll();
    if(file.error()!=QFileDevice::NoError || bytes.size()>maximumPayload
        || sha(bytes)!=manifest.value("sha256").toString().toLatin1()) throw InvalidCache();
    return bytes;
}

void validateRecords(const QList<SemanticSymbolRecord>& records,
    const QList<SemanticRelationship>& relationships, const SemanticAnalysisInput& input)
{
    QSet<QString> identities;
    QSet<QString> validatedFiles;
    for(const auto& record:records) {
        if(!record.stableKey.isValid()
            || int(record.declarationKind)<0 || int(record.declarationKind)>int(SymbolTaxonomy::DeclarationKind::User)
            || int(record.usageRole)<0 || int(record.usageRole)>int(SymbolTaxonomy::SymbolUsageRole::Process)
            || int(record.collectorKind)<0 || int(record.collectorKind)>int(SymbolTaxonomy::CollectorKind::PackageImport)) throw InvalidCache();
        const QString& file = record.location.fileName;
        if (!validatedFiles.contains(file)) {
            if (!input.sources.contains(normalized(file))) throw InvalidCache();
            validatedFiles.insert(file);
        }
        if (!relationships.isEmpty())
            identities.insert(record.stableKey.toString());
    }
    for(const auto& edge:relationships)
        if(!identities.contains(edge.fromStableKey.toString()) || !identities.contains(edge.toStableKey.toString())) throw InvalidCache();
}
}

// Numeric references are local to this shard on disk. The caller binds each
// template's declaration endpoints once to the fresh snapshot.
class SemanticRelationshipCacheCodec {
public:
    template<class PatternIO>
    static void transfer(Blocks& blocks, bool reading, SemanticRelationshipRows& rows,
                         int count, PatternIO patternIO) {
        qint64 budget = maximumDecoded;
        auto block = [&](auto operation) {
            if (reading) blocks.read(budget,operation);
            else blocks.write(budget,operation);
        };
        int patterns=int(rows.patternCount()), objects=int(rows.objects.size()), processes=int(rows.processes.size());
        block([&](Codec& c){c(patterns,objects,processes);});
        if (patterns < 0 || patterns > count || (count && !patterns) || objects < 0
            || objects > qint64(count)*2 || processes < 0 || processes > count) throw InvalidCache();
        batches(patterns,2048,[&](int first,int end) {
            block([&](Codec& c) {
                c.check(qint64(end-first)*sizeof(SemanticRelationship));
                for (int i=first;i<end;++i) {
                    auto& pattern = reading ? rows.patterns.emplace_back() : rows.patterns[i];
                    patternIO(c,pattern);
                }
            });
        });
        QSet<SemanticRelationshipRows::Object> uniqueObjects;
        batches(objects,4096,[&](int first,int end) {
            block([&](Codec& c) {
                c.check(qint64(end-first)*sizeof(SemanticRelationshipRows::Object));
                for (int i=first;i<end;++i) {
                    auto& object = reading ? rows.objects.emplaceBack()
                        : const_cast<SemanticRelationshipRows::Object&>(rows.objects.at(i));
                    c(object.first,object.second);
                    if (reading && uniqueObjects.contains(object)) throw InvalidCache();
                    if (reading) uniqueObjects.insert(object);
                }
            });
        });
        QSet<QString> uniqueProcesses;
        batches(processes,4096,[&](int first,int end) {
            block([&](Codec& c) {
                c.check(qint64(end-first)*sizeof(QString));
                for (int i=first;i<end;++i) {
                    auto& process = reading ? rows.processes.emplaceBack() : const_cast<QString&>(rows.processes.at(i));
                    c(process);
                    if (reading && uniqueProcesses.contains(process)) throw InvalidCache();
                    if (reading) uniqueProcesses.insert(process);
                }
            });
        });
        batches(count,4096,[&](int first,int end) {
            block([&](Codec& c) {
                c.check(qint64(end-first)*sizeof(SemanticRelationshipRows::Occurrence));
                for (int i=first;i<end;++i) {
                    auto& row = reading ? rows.occurrences.emplaceBack()
                        : const_cast<SemanticRelationshipRows::Occurrence&>(rows.occurrences.at(i));
                    c(row.pattern,row.fromObject,row.toObject,row.process);
                    if (!reading) continue;
                    if (row.pattern < 0 || row.pattern >= patterns) throw InvalidCache();
                    if (rows.patterns[row.pattern].signalDependency) {
                        if (row.fromObject<0 || row.fromObject>=objects || row.toObject<0
                            || row.toObject>=objects || row.process<0 || row.process>=processes) throw InvalidCache();
                    } else if (row.fromObject!=-1 || row.toObject!=-1 || row.process!=-1) throw InvalidCache();
                }
            });
        });
    }
};

QString SemanticWorkspaceCache::directory(const QString& workspace, bool localFallback)
{
    if(workspace.trimmed().isEmpty()) return {};
    if(!localFallback) return QDir(workspace).filePath(QStringLiteral(".zeroslack/cache/semantic"));
    const auto isolatedProfile=qEnvironmentVariable("ZEROSLACK_PROFILE_ROOT");
    const auto cacheRoot=isolatedProfile.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
        : QDir(isolatedProfile).filePath("cache");
    return QDir(cacheRoot)
        .filePath(QStringLiteral("ZeroSlack/semantic/")+QString::fromLatin1(sha(normalized(workspace).toUtf8())));
}

bool SemanticWorkspaceCache::ownsPath(const QString& workspace, const QString& path)
{
    if(workspace.isEmpty() || path.isEmpty()) return false;
    const auto root=normalized(directory(workspace)), candidate=normalized(path);
    return candidate==root || candidate.startsWith(root+'/');
}

std::optional<WorkspaceAnalysisResult> SemanticWorkspaceCache::restore(
    const SemanticAnalysisRequest& request, const QHash<QString, SemanticAnalysisBandMetadata>& bands,
    const std::function<bool()>& cancelled)
{
    if(!request.project.isOpen() || !request.project.sourceDiscoveryComplete || request.triviaOnlyGate) return {};
    const PathCase::Scope directoryModes;
    QElapsedTimer total; total.start();
    for(bool fallback:{false,true}) try {
        if(cancelled && cancelled()) return {};
        QElapsedTimer phase; phase.start();
        int version=0;
        QByteArray savedConfiguration;
        auto bytes=readPayload(directory(request.project.workspaceRoot,fallback)+"/current.zscache",
            savedConfiguration,version);
        Codec codec(bytes,true,cancelled);
        Blocks blocks(bytes,cancelled);
        qint64 metadataBudget=maximumDecoded;
        SemanticAnalysisInput saved;
        if(version==1) codec(saved);
        else blocks.read(metadataBudget,[&](Codec& block){block(saved);});
        for(const auto& source:saved.sources) if(source.overridden) throw InvalidCache();
        WorkspaceAnalysisResult result;
        result.cacheReadMs=phase.restart();
        SemanticAnalysisRequest diskRequest=request; diskRequest.sourceOverrides.clear(); diskRequest.documentRevisions.clear();
        SemanticInputCapture disk(diskRequest);
        if(!cleanInputs(request,saved,disk,cancelled)) throw InvalidCache();
        for(const auto& root:request.project.systemVerilogFiles)
            if(!saved.sources.contains(normalized(root))) throw InvalidCache();
        result.cacheValidationMs=phase.restart();
        QStringList contentFiles;
        QList<SemanticSymbolRecord> records;
        QList<SemanticRelationship> relationships;
        QList<SemanticDiagnostic> diagnostics;
        QHash<QString,QList<EffectiveValueFact>> facts;
        QHash<QString,SemanticFileDependencyFacts> dependencyFacts;
        QHash<QString,QStringList> observed;
        Layout layout;
        const auto validateConfiguration = [&] {
            // Earlier cache headers include editor scheduling bands. Verify the complete
            // stored key against today's semantic inputs, then apply today's priorities.
            if (configuration(request.project, request.runtimePolicy, result.fileAnalysisBands) != savedConfiguration)
                throw InvalidCache();
            result.fileAnalysisBands = bands;
        };
        if(version==1) {
            codec(contentFiles,records,relationships,diagnostics,facts,dependencyFacts,observed,result.fileAnalysisBands);
            if(!codec.atEnd()) throw InvalidCache();
            validateConfiguration();
        } else {
            blocks.read(metadataBudget,[&](Codec& block){block(contentFiles,layout.recordCount,layout.factCounts,layout.owners,
                layout.edgeCounts,diagnostics,dependencyFacts,observed,result.fileAnalysisBands);});
            validateConfiguration();
            layout.validate(contentFiles);
            batches(layout.recordCount,64,[&](int first,int end) {
                blocks.read(metadataBudget,[&](Codec& block) {
                    block.check(qint64(end-first)*sizeof(SemanticSymbolRecord));
                    for(int i=first;i<end;++i) block(records.emplaceBack());
                });
            });
            for(int f=0;f<contentFiles.size();++f) {
                auto& values=facts[contentFiles.at(f)];
                batches(layout.factCounts.at(f),2048,[&](int first,int end) {
                    blocks.read(metadataBudget,[&](Codec& block) {
                        block.check(qint64(end-first)*sizeof(EffectiveValueFact));
                        for(int i=first;i<end;++i) block(values.emplaceBack());
                    });
                });
            }
        }
        validateRecords(records,relationships,saved);
        QHash<QString,QString> contents;
        for(const auto& file:contentFiles) {
            const auto source=saved.sources.constFind(normalized(file));
            if(source==saved.sources.cend() || !source->readable) throw InvalidCache();
            contents.insert(file,source->text);
        }
        result.dependencyGraph=SemanticDependencyGraph::fromFacts(request.project,std::move(dependencyFacts),std::move(observed),cancelled);
        if(!disk.stillMatchesDisk(cancelled)) throw InvalidCache();
        // Fresh local identities and computation/document revisions belong to
        // this process. The persistent generation is never installed directly.
        const auto revision=request.computationRevision ? request.computationRevision
            : EffectiveValueService::getInstance()->beginComputation(contents.keys());
        QHash<QString,std::uint64_t> revisions;
        for(auto it=request.documentRevisions.cbegin();it!=request.documentRevisions.cend();++it)
            revisions.insert(normalized(it.key()),it.value());
        QHash<QString,std::uint64_t> revisionsBySpelling;
        const auto documentRevision = [&](const QString& file) -> std::uint64_t {
            if (revisions.isEmpty()) return 0;
            auto found = revisionsBySpelling.constFind(file);
            if (found == revisionsBySpelling.cend())
                found = revisionsBySpelling.insert(file, revisions.value(normalized(file)));
            return found.value();
        };
        int handle=1;
        QHash<QString,int> handles;
        for(auto& record:records) {
            record.localHandle=handle++;
            if (!relationships.isEmpty()) handles.insert(record.stableKey.toString(),record.localHandle);
            record.presentation.computationRevision=revision;
            record.presentation.documentRevision=documentRevision(record.location.fileName);
        }
        for(auto& edge:relationships) { edge.fromId=handles.value(edge.fromStableKey.toString(),-1); edge.toId=handles.value(edge.toStableKey.toString(),-1); }
        for(auto& diagnostic:diagnostics) {
            diagnostic.computationRevision=revision; diagnostic.documentRevision=documentRevision(diagnostic.fileName);
        }
        for(auto it=facts.begin();it!=facts.end();++it) for(auto& fact:it.value()) {
            fact.computationRevision=revision; fact.documentRevision=documentRevision(fact.fileName);
        }
        result.request=request; result.request.computationRevision=revision;
        result.generation=request.generation; result.analysisRevision=revision;
        result.documentRevisionsByFile=revisions;
        auto captured=std::make_shared<SemanticAnalysisInput>(*disk.seal());
        captured->documentRevisions=revisions;
        for(auto it=request.sourceOverrides.cbegin();it!=request.sourceOverrides.cend();++it) {
            auto& source=captured->sources[normalized(it.key())]; source.overridden=true; source.rawSha256.clear();
        }
        result.input=std::move(captured);
        auto snapshot=std::make_shared<SemanticIndexSnapshot>(SemanticIndexSnapshot::fromSymbolRecords(
            std::move(records),std::move(relationships),std::move(diagnostics),std::move(contents)));
        if(version!=1) {
            for(int file=0;file<layout.owners.size();++file) {
                const auto& owner=layout.owners.at(file);
                QHash<QString,QString> evidenceOwners;
                const auto checkOwner = [&](const SemanticRelationship& edge) {
                    auto evidence=edge.evidenceRange.fileName;
                    if(evidence.isEmpty()) evidence=snapshot->recordForProjectionHandle(edge.fromId).stableKey.fileName;
                    auto found=evidenceOwners.constFind(evidence);
                    if(found==evidenceOwners.cend()) found=evidenceOwners.insert(evidence,normalized(evidence));
                    if(*found!=owner) throw InvalidCache();
                };
                if (version >= 3) {
                    auto rows = std::make_shared<SemanticRelationshipRows>();
                    QHash<int,std::pair<int,SymbolStableKey>> bindings;
                    const auto bind = [&](int& handle,SymbolStableKey& key) {
                        if (handle<=0 || handle>layout.recordCount) throw InvalidCache();
                        auto found=bindings.constFind(handle);
                        if (found==bindings.cend()) {
                            const auto source=snapshot->recordForProjectionHandle(handle);
                            const auto bound=snapshot->getSymbolRecordByStableKey(source.stableKey);
                            if (!bound.stableKey.isValid()) throw InvalidCache();
                            found=bindings.insert(handle,{bound.localHandle,bound.stableKey});
                        }
                        handle=found->first;
                        key=found->second;
                    };
                    SemanticRelationshipCacheCodec::transfer(blocks,true,*rows,layout.edgeCounts.at(file),
                        [&](Codec& block,SemanticRelationship& edge) {
                            block(edge.fromId,edge.toId);
                            bind(edge.fromId,edge.fromStableKey);
                            bind(edge.toId,edge.toStableKey);
                            edgeFields(block,edge);
                            checkOwner(edge);
                        });
                    if (!snapshot->installRelationshipRows(owner,std::move(rows),true)) throw InvalidCache();
                    continue;
                }
                QList<SemanticRelationship> edges;
                qint64 shardBudget=maximumDecoded;
                batches(layout.edgeCounts.at(file),4096,[&](int first,int end) {
                    blocks.read(shardBudget,[&](Codec& block) {
                        for(int i=first;i<end;++i) {
                            auto& edge=edges.emplaceBack();
                            block(edge.fromId,edge.toId);
                            if(edge.fromId<=0 || edge.fromId>layout.recordCount
                                || edge.toId<=0 || edge.toId>layout.recordCount) throw InvalidCache();
                            edgeFields(block,edge);
                            checkOwner(edge);
                        }
                    });
                });
                const auto previous=snapshot->relationshipCount();
                snapshot->replaceRelationshipShard(owner,std::move(edges));
                if(snapshot->relationshipCount()-previous!=layout.edgeCounts.at(file)) throw InvalidCache();
            }
            if(!blocks.atEnd()) throw InvalidCache();
        }
        snapshot->m_dependencies = std::make_shared<const SemanticDependencyGraph>(result.dependencyGraph);
        result.preparedSnapshot=std::move(snapshot);
        result.preparedEffectiveFactsState=EffectiveValueService::prepareDocumentFactsState(std::move(facts),
            result.preparedSnapshot->fileContentsView(),{},revisions,revision);
        result.preparedRelationshipState=std::make_shared<SymbolRelationshipEngine::PreparedRelationshipState>();
        result.preparedRelationshipState->snapshot=result.preparedSnapshot; result.relationshipDeltaPrepared=true;
        result.totalSymbols=result.preparedSnapshot->symbolRecordCount();
        result.incrementalPlan.reason=request.reason; result.incrementalPlan.impact=SemanticChangeImpact::WorkspaceConfig;
        result.incrementalPlan.affectedFiles=request.project.systemVerilogFiles;
        result.incrementalPlan.changedFiles=request.changedFiles;
        result.incrementalPlan.authoritativeWorkspaceReplace=true;
        result.reusedWorkspace=true; result.persistentCacheHit=true;
        result.cachePreparationMs=phase.elapsed(); result.workerElapsedMs=total.elapsed();
        if(cancelled && cancelled()) return {};
        return result;
    } catch(const std::exception&) { if(cancelled && cancelled()) return {}; }
    return {};
}

bool SemanticWorkspaceCache::store(const PublishedWorkspaceSemanticState& state,
    const QHash<QString, SemanticAnalysisBandMetadata>& bands,
    const std::function<bool()>& cancelled, QString* reason)
{
    const PathCase::Scope directoryModes;
    const auto fail=[&](const QString& detail) { if(reason) *reason=detail; return false; };
    QString section=QStringLiteral("inputs");
    try {
        if(!state.project.isOpen() || !state.project.sourceDiscoveryComplete || !state.input || !state.snapshot
            || !state.dependencyGraph.isValidFor(state.project)
            || (cancelled && cancelled())) return fail("ineligible");
        SemanticAnalysisRequest request; request.project=state.project; request.runtimePolicy=state.policy;
        SemanticInputCapture disk(request);
        if(!cleanInputs(request,*state.input,disk,cancelled)) return fail("inputs changed or contain unsaved edits");
        auto input=*disk.seal(); input.generation=0; input.documentRevisions.clear();
        const auto& contents=state.snapshot->fileContentsView();
        auto contentFiles=contents.keys(); contentFiles.sort();
        for(const auto& file:contentFiles)
            if(!input.sources.contains(normalized(file)) || !input.sources.value(normalized(file)).readable
                || input.sources.value(normalized(file)).text!=contents.value(file)) return fail("snapshot/input mismatch");
        auto records=state.snapshot->symbolRecordsView();
        validateRecords(records,{},input);
        QHash<int,int> wireIds;
        for(int i=0;i<records.size();++i) wireIds.insert(records.at(i).localHandle,i+1);
        auto diagnostics=state.snapshot->rawDiagnostics();
        QHash<QString,QList<EffectiveValueFact>> facts;
        for(const auto& file:contentFiles) facts.insert(file,EffectiveValueService::capturedFacts(state.facts,file,contents.value(file)));
        auto dependencyFacts=state.dependencyGraph.fileFacts(); auto observed=state.dependencyGraph.observedIncludeFiles(); auto valueBands=bands;
        Layout layout; layout.recordCount=records.size(); layout.owners=state.snapshot->relationshipOwnerFiles();
        layout.owners.sort();
        for(const auto& file:contentFiles) layout.factCounts.append(facts.constFind(file)->size());
        for(const auto& file:layout.owners) layout.edgeCounts.append(state.snapshot->relationshipCount(file));
        layout.validate(contentFiles);
        QByteArray payload; Blocks blocks(payload,cancelled);
        qint64 metadataBudget=maximumDecoded;
        blocks.write(metadataBudget,[&](Codec& block){block(input);});
        section=QStringLiteral("workspace metadata");
        blocks.write(metadataBudget,[&](Codec& block){block(contentFiles,layout.recordCount,layout.factCounts,layout.owners,
            layout.edgeCounts,diagnostics,dependencyFacts,observed,valueBands);});
        section=QStringLiteral("symbol records");
        batches(layout.recordCount,64,[&](int first,int end) {
            blocks.write(metadataBudget,[&](Codec& block){
                block.check(qint64(end-first)*sizeof(SemanticSymbolRecord));
                for(int i=first;i<end;++i) block(const_cast<SemanticSymbolRecord&>(records.at(i)));
            });
        });
        section=QStringLiteral("effective values");
        for(const auto& file:contentFiles) {
            const auto& values=facts.constFind(file).value();
            batches(values.size(),2048,[&](int first,int end) {
                blocks.write(metadataBudget,[&](Codec& block){
                    block.check(qint64(end-first)*sizeof(EffectiveValueFact));
                    for(int i=first;i<end;++i) block(const_cast<EffectiveValueFact&>(values.at(i)));
                });
            });
        }
        for(const auto& owner:layout.owners) {
            section=QStringLiteral("relationships in ")+QFileInfo(owner).fileName();
            // Codec's write path only reads its input. Keep Qt lists shared
            // with the immutable publication while its queries run concurrently.
            const auto& rows = *state.snapshot->m_relationshipsByOwner.value(owner)->rows;
            SemanticRelationshipCacheCodec::transfer(blocks,false,const_cast<SemanticRelationshipRows&>(rows),int(rows.size()),
                [&](Codec& block,SemanticRelationship& edge) {
                    int from=wireIds.value(edge.fromId), to=wireIds.value(edge.toId);
                    if(!from || !to) throw InvalidCache();
                    block(from,to); edgeFields(block,edge);
                });
        }
        const auto manifest=QJsonDocument(QJsonObject{{"protocol",int(protocol)},{"generator",generator()},
            {"configuration",QString::fromLatin1(configuration(state.project,state.policy,bands))},
            {"complete",true},{"payloadBytes",payload.size()},{"sha256",QString::fromLatin1(sha(payload))}}).toJson(QJsonDocument::Compact);
        for(bool fallback:{false,true}) {
            const auto folder=directory(state.project.workspaceRoot,fallback);
            if(!QDir().mkpath(folder)) continue;
            QLockFile lock(folder+"/current.lock"); lock.setStaleLockTime(30000);
            if(!lock.tryLock(0)) {
                if(lock.error()==QLockFile::LockFailedError) return fail("another cache writer is active");
                continue;
            }
            QSaveFile file(folder+"/current.zscache"); file.setDirectWriteFallback(false);
            if(!file.open(QIODevice::WriteOnly)) continue;
            QDataStream output(&file); output.setByteOrder(QDataStream::LittleEndian);
            if(file.write(magic)!=magic.size()) return fail("write failed");
            output<<quint32(manifest.size());
            if(file.write(manifest)!=manifest.size() || file.write(payload)!=payload.size()
                || output.status()!=QDataStream::Ok || !disk.stillMatchesDisk(cancelled)
                || (cancelled && cancelled())) return fail("write cancelled or inputs changed");
            if(!file.commit()) return fail("atomic commit failed");
            if(reason) reason->clear(); return true;
        }
        return fail("no writable cache location");
    } catch(const std::exception& error) { return fail(section + QStringLiteral(": ") + QString::fromUtf8(error.what())); }
}
